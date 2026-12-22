// SPDX-License-Identifier: GPL-3.0-only
package org.prismlauncher;

import java.lang.instrument.ClassFileTransformer;
import java.lang.instrument.Instrumentation;
import java.nio.file.Files;
import java.nio.file.NoSuchFileException;
import java.nio.file.Path;
import java.nio.file.Paths;
import java.security.MessageDigest;
import java.security.ProtectionDomain;
import java.util.concurrent.TimeUnit;
import org.objectweb.asm.ClassReader;
import org.objectweb.asm.ClassWriter;
import org.objectweb.asm.tree.ClassNode;
import org.objectweb.asm.tree.InsnList;
import org.objectweb.asm.tree.InsnNode;
import org.objectweb.asm.tree.LdcInsnNode;
import org.objectweb.asm.tree.MethodInsnNode;
import org.objectweb.asm.tree.MethodNode;
import org.objectweb.asm.tree.TypeInsnNode;
import org.objectweb.asm.tree.VarInsnNode;

import static org.objectweb.asm.Opcodes.*;

/** Windows-only unattended tests. Never used by interactive demo launches. */
final class AutomationDemo implements ClassFileTransformer {

    static void install(Instrumentation instrumentation, String expected) throws Exception {
        final long started = System.nanoTime();
        final int seconds = Integer.parseInt(System.getProperty("niijima.automationSeconds", "600"));
        if (seconds < 60 || seconds > 5400) throw new IllegalArgumentException("Invalid demo time budget");
        final long limit = TimeUnit.SECONDS.toNanos(seconds);
        final Path root = Paths.get(".niijima-test");
        final Path lock = root.resolve("runner.lock");
        final byte[] run = Files.readAllBytes(lock);
        final Path plan = root.resolve(new String(run, "US-ASCII")).resolve("plan.json");
        if (!Boolean.getBoolean("niijima.background") || !MessageDigest.isEqual(run, Files.readAllBytes(root.resolve("demo.used")))
                || !matches(root.resolve("request.json"), expected)) {
            throw new IllegalStateException("Invalid automation demo request");
        }

        // Independent of render ticks, the helper mod, and the lifetime of the launcher.
        final String digest = expected;
        Thread watchdog = new Thread("Niijima demo deadline") {
            @Override public void run() {
                try {
                    while (System.nanoTime() - started < limit) {
                        Thread.sleep(Math.max(1L, Math.min(500L, TimeUnit.NANOSECONDS.toMillis(limit - (System.nanoTime() - started)))));
                        if (!MessageDigest.isEqual(run, Files.readAllBytes(lock))) break;
                        // ClientTest atomically moves request.json to <uuid>/plan.json.
                        try {
                            if (!matches(root.resolve("request.json"), digest)) break;
                        } catch (NoSuchFileException moved) {
                            if (!matches(plan, digest)) break;
                        }
                    }
                } catch (Exception error) {
                    System.err.println("[Niijima] Automation no longer supervised: " + error);
                }
                Runtime.getRuntime().halt(124);
            }
        };
        watchdog.setDaemon(true);
        watchdog.start();
        instrumentation.addTransformer(new AutomationDemo());
        System.setProperty("niijima.demoGuard", "true");
        System.err.println("[Niijima] Automation demo: " + seconds + " s limit, hidden window, private singleplayer only");
    }

    private static boolean matches(Path file, String expected) throws Exception {
        byte[] bytes = Files.readAllBytes(file);
        byte[] hash = MessageDigest.getInstance("SHA-256").digest(bytes);
        StringBuilder actual = new StringBuilder(64);
        for (byte b : hash) actual.append(String.format("%02x", b & 255));
        return expected.equals(actual.toString());
    }

    @Override public byte[] transform(ClassLoader loader, String name, Class<?> type,
                                      ProtectionDomain domain, byte[] bytes) {
        if (!DemoPatch.GLFW.equals(name) && !DemoPatch.CONNECTION.equals(name)
                && !DemoPatch.LISTENER.equals(name) && !DemoPatch.SERVER.equals(name)) return null;
        return DemoPatch.apply(name, bytes);
    }
}

// Keep ASM out of premain's verifier path. ForgeWrapper installs the module layer first.
final class DemoPatch {
    static final String GLFW = "org/lwjgl/glfw/GLFW";
    static final String CONNECTION = "net/minecraft/network/Connection";
    static final String LISTENER = "net/minecraft/server/network/ServerConnectionListener";
    static final String SERVER = "net/minecraft/client/server/IntegratedServer";

    static byte[] apply(String name, byte[] bytes) {
        try {
            ClassNode node = new ClassNode();
            new ClassReader(bytes).accept(node, 0);
            int changes = 0;
            for (MethodNode method : node.methods) {
                if (GLFW.equals(name)) {
                    changes |= hideWindow(method);
                } else if ((CONNECTION.equals(name) && method.desc.startsWith("(Ljava/net/InetSocketAddress;Z"))
                        || (LISTENER.equals(name) && method.desc.equals("(Ljava/net/InetAddress;I)V"))) {
                    // Keep the integrated server's in-memory transport. Deny TCP in either direction.
                    clear(method);
                    method.instructions.add(new TypeInsnNode(NEW, "java/lang/SecurityException"));
                    method.instructions.add(new InsnNode(DUP));
                    method.instructions.add(new LdcInsnNode("No multiplayer during automation"));
                    method.instructions.add(new MethodInsnNode(INVOKESPECIAL, "java/lang/SecurityException",
                            "<init>", "(Ljava/lang/String;)V", false));
                    method.instructions.add(new InsnNode(ATHROW));
                    changes++;
                } else if (SERVER.equals(name) && method.desc.equals("(Lnet/minecraft/world/level/GameType;ZI)Z")) {
                    clear(method);
                    method.instructions.add(new InsnNode(ICONST_0));
                    method.instructions.add(new InsnNode(IRETURN));
                    changes++;
                }
            }
            if (GLFW.equals(name) ? changes != 7 : changes == 0) throw new IllegalStateException("Unknown API: " + name);
            ClassWriter writer = new ClassWriter(ClassWriter.COMPUTE_MAXS);
            node.accept(writer);
            System.err.println("[Niijima] Restricted automation: " + name);
            return writer.toByteArray();
        } catch (Throwable failure) {
            // A transformer exception alone is ignored by the JVM. Never fall back to an interactive window.
            System.err.println("[Niijima] Cannot enforce automation restrictions: " + failure);
            Runtime.getRuntime().halt(125);
            return null;
        }
    }

    private static void clear(MethodNode method) {
        method.instructions.clear();
        method.tryCatchBlocks.clear();
        if (method.localVariables != null) method.localVariables.clear();
        method.visibleLocalVariableAnnotations = null;
        method.invisibleLocalVariableAnnotations = null;
    }

    private static int hideWindow(MethodNode method) {
        if ("nglfwCreateWindow".equals(method.name) && "(IIJJJ)J".equals(method.desc)) {
            InsnList hints = new InsnList();
            for (int hint : new int[] {0x20004, 0x20001, 0x2000C}) { // visible, focused, focus on show
                hints.add(new LdcInsnNode(hint));
                hints.add(new InsnNode(ICONST_0));
                hints.add(new MethodInsnNode(INVOKESTATIC, GLFW, "glfwWindowHint", "(II)V", false));
            }
            hints.add(new InsnNode(LCONST_0));
            hints.add(new VarInsnNode(LSTORE, 4)); // no fullscreen monitor
            method.instructions.insert(hints);
            return 1;
        }
        String name = method.name;
        if ("glfwShowWindow".equals(name) || "glfwFocusWindow".equals(name) || "glfwRequestWindowAttention".equals(name)
                || "glfwRestoreWindow".equals(name) || "glfwSetWindowMonitor".equals(name) || "glfwSetCursorPos".equals(name)
                || "glfwSetInputMode".equals(name)) {
            clear(method);
            method.instructions.add(new InsnNode(RETURN));
            return "glfwShowWindow".equals(name) ? 2 : "glfwFocusWindow".equals(name) ? 4 : 0;
        }
        return 0;
    }
}

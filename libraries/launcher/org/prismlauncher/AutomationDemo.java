// SPDX-License-Identifier: GPL-3.0-only
package org.prismlauncher;

import java.nio.file.Files;
import java.nio.file.NoSuchFileException;
import java.nio.file.Path;
import java.nio.file.Paths;
import java.security.MessageDigest;
import java.util.concurrent.TimeUnit;
import org.objectweb.asm.ClassReader;
import org.objectweb.asm.ClassWriter;
import org.objectweb.asm.tree.ClassNode;
import org.objectweb.asm.tree.FrameNode;
import org.objectweb.asm.tree.InsnList;
import org.objectweb.asm.tree.InsnNode;
import org.objectweb.asm.tree.JumpInsnNode;
import org.objectweb.asm.tree.LabelNode;
import org.objectweb.asm.tree.LdcInsnNode;
import org.objectweb.asm.tree.MethodInsnNode;
import org.objectweb.asm.tree.MethodNode;
import org.objectweb.asm.tree.TypeInsnNode;
import org.objectweb.asm.tree.VarInsnNode;

import static org.objectweb.asm.Opcodes.*;

/** Windows-only unattended tests. Never used by interactive demo launches. */
final class AutomationDemo {

    static void install(String expected) throws Exception {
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
}

// Keep ASM out of premain's verifier path. ForgeWrapper installs the module layer first.
final class AutomationPatch {
    static final String GLFW = "org/lwjgl/glfw/GLFW";
    static final String CONNECTION = "net/minecraft/network/Connection";
    static final String LISTENER = "net/minecraft/server/network/ServerConnectionListener";
    static final String SERVER = "net/minecraft/client/server/IntegratedServer";

    static byte[] apply(String name, byte[] bytes, boolean demo) {
        ClassNode node = new ClassNode();
        new ClassReader(bytes).accept(node, 0);
        if (GLFW.equals(name)) {
            int changes = 0;
            for (MethodNode method : node.methods) changes |= hideWindow(method, demo);
            if (changes != 31) throw new IllegalStateException("Unknown GLFW window or cursor API");
            System.err.println("[Niijima] Background window and cursor guard active");
        } else if (demo) {
            restrictMultiplayer(name, node);
            System.err.println("[Niijima] Restricted automation: " + name);
        }
        ClassWriter writer = new ClassWriter(ClassWriter.COMPUTE_MAXS);
        node.accept(writer);
        return writer.toByteArray();
    }

    private static void restrictMultiplayer(String name, ClassNode node) {
        int changes = 0;
        for (MethodNode method : node.methods) {
            if ((CONNECTION.equals(name) && method.desc.startsWith("(Ljava/net/InetSocketAddress;Z"))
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
        if (changes == 0) throw new IllegalStateException("Unknown API: " + name);
    }

    private static void clear(MethodNode method) {
        method.instructions.clear();
        method.tryCatchBlocks.clear();
        if (method.localVariables != null) method.localVariables.clear();
        method.visibleLocalVariableAnnotations = null;
        method.invisibleLocalVariableAnnotations = null;
    }

    private static int hideWindow(MethodNode method, boolean demo) {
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
        if ("glfwSetInputMode".equals(name) && "(JII)V".equals(method.desc)) {
            if (demo) {
                clear(method);
                method.instructions.add(new InsnNode(RETURN));
            } else {
                // Only GLFW_CURSOR can clip the desktop. Keep the game's other input modes.
                InsnList guard = new InsnList();
                LabelNode other = new LabelNode();
                guard.add(new VarInsnNode(ILOAD, 2));
                guard.add(new LdcInsnNode(0x33001)); // GLFW_CURSOR
                guard.add(new JumpInsnNode(IF_ICMPNE, other));
                guard.add(new InsnNode(RETURN));
                guard.add(other);
                guard.add(new FrameNode(F_SAME, 0, null, 0, null));
                method.instructions.insert(guard);
            }
            return 16;
        }
        if ("glfwShowWindow".equals(name) || "glfwFocusWindow".equals(name) || "glfwRequestWindowAttention".equals(name)
                || "glfwRestoreWindow".equals(name) || "glfwMaximizeWindow".equals(name)
                || "glfwSetWindowMonitor".equals(name) || "glfwSetCursorPos".equals(name)) {
            clear(method);
            method.instructions.add(new InsnNode(RETURN));
            if ("glfwShowWindow".equals(name)) return 2;
            if ("glfwFocusWindow".equals(name)) return 4;
            if ("glfwSetCursorPos".equals(name)) return 8;
        }
        return 0;
    }
}

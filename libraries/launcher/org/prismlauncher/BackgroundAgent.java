// SPDX-License-Identifier: GPL-3.0-only
package org.prismlauncher;

import java.lang.instrument.ClassFileTransformer;
import java.lang.instrument.Instrumentation;
import java.security.ProtectionDomain;
import org.objectweb.asm.ClassReader;
import org.objectweb.asm.ClassWriter;
import org.objectweb.asm.Label;
import org.objectweb.asm.tree.*;
import static org.objectweb.asm.Opcodes.*;

/** Forge shows its first window before Minecraft mixins are available. */
public final class BackgroundAgent {
    public static void premain(String args, final Instrumentation instrumentation) throws Exception {
        String demo = System.getProperty("niijima.automationDemo");
        if (demo != null) {
            AutomationDemo.install(instrumentation, demo);
            return; // Do not show even the early Forge window in the unattended demo.
        }
        if (!Boolean.getBoolean("niijima.background")) return;
        instrumentation.addTransformer(new ClassFileTransformer() {
            @Override
            public byte[] transform(ClassLoader loader, String name, Class<?> type, ProtectionDomain domain, byte[] bytes) {
                if (!"net/minecraftforge/fml/earlydisplay/DisplayWindow".equals(name)) return null;
                instrumentation.removeTransformer(this);
                try {
                    return EarlyWindowPatch.apply(bytes);
                } catch (RuntimeException | LinkageError error) {
                    System.err.println("[Niijima] Skipping early window patch: " + error);
                    return null;
                }
            }
        });
    }
}

// Keep ASM out of premain's verifier path for instances without Forge.
final class EarlyWindowPatch {
    private static final String GLFW = "org/lwjgl/glfw/GLFW";
    private static final int FOCUS_ON_SHOW = 0x0002000C;

    static byte[] apply(byte[] bytes) {
        ClassNode window = new ClassNode();
        new ClassReader(bytes).accept(window, 0);
        for (MethodNode method : window.methods) {
            if (!method.name.equals("initWindow") || !method.desc.equals("(Ljava/lang/String;)V")) continue;
            MethodInsnNode show = null;
            for (AbstractInsnNode insn : method.instructions) {
                if (insn.getOpcode() != INVOKESTATIC) continue;
                MethodInsnNode call = (MethodInsnNode) insn;
                if (GLFW.equals(call.owner) && "glfwShowWindow".equals(call.name) && "(J)V".equals(call.desc)) {
                    if (show != null) throw new IllegalStateException("multiple early window shows");
                    show = call;
                }
            }
            if (show == null) break;

            // Keep the call inside Forge's class loader, where the game's LWJGL is visible.
            MethodNode display = backgroundShow();
            window.methods.add(display);
            show.owner = window.name;
            show.name = display.name;
            ClassWriter writer = new ClassWriter(ClassWriter.COMPUTE_MAXS);
            window.accept(writer);
            return writer.toByteArray();
        }
        throw new IllegalStateException("unrecognized Forge early window");
    }

    private static MethodNode backgroundShow() {
        MethodNode m = new MethodNode(ACC_PRIVATE | ACC_STATIC | ACC_SYNTHETIC, "niijima$showBehind", "(J)V", null, null);
        Label fallback = new Label();
        m.visitVarInsn(LLOAD, 0);
        m.visitMethodInsn(INVOKESTATIC, "org/lwjgl/glfw/GLFWNativeWin32", "glfwGetWin32Window", "(J)J", false);
        m.visitInsn(LCONST_1); // HWND_BOTTOM
        for (int i = 0; i < 4; i++) m.visitInsn(ICONST_0);
        m.visitLdcInsn(0x40 | 0x10 | 0x02 | 0x01); // SHOWWINDOW | NOACTIVATE | NOMOVE | NOSIZE
        m.visitMethodInsn(INVOKESTATIC, "org/lwjgl/system/windows/User32", "SetWindowPos", "(JJIIIII)Z", false);
        m.visitJumpInsn(IFEQ, fallback);
        m.visitLdcInsn("Niijima");
        m.visitMethodInsn(INVOKESTATIC, "org/slf4j/LoggerFactory", "getLogger", "(Ljava/lang/String;)Lorg/slf4j/Logger;", false);
        m.visitLdcInsn("Background launch: showed early window at HWND_BOTTOM without activation");
        m.visitMethodInsn(INVOKEINTERFACE, "org/slf4j/Logger", "info", "(Ljava/lang/String;)V", true);
        m.visitInsn(RETURN);

        // If Windows refuses the placement, retain GLFW's non-focusing show.
        m.visitLabel(fallback);
        m.visitFrame(F_SAME, 0, null, 0, null);
        m.visitVarInsn(LLOAD, 0);
        m.visitInsn(DUP2);
        m.visitLdcInsn(FOCUS_ON_SHOW);
        m.visitMethodInsn(INVOKESTATIC, GLFW, "glfwGetWindowAttrib", "(JI)I", false);
        m.visitVarInsn(ISTORE, 2);
        m.visitInsn(DUP2);
        m.visitLdcInsn(FOCUS_ON_SHOW);
        m.visitInsn(ICONST_0);
        m.visitMethodInsn(INVOKESTATIC, GLFW, "glfwSetWindowAttrib", "(JII)V", false);
        m.visitInsn(DUP2);
        m.visitMethodInsn(INVOKESTATIC, GLFW, "glfwShowWindow", "(J)V", false);
        m.visitLdcInsn(FOCUS_ON_SHOW);
        m.visitVarInsn(ILOAD, 2);
        m.visitMethodInsn(INVOKESTATIC, GLFW, "glfwSetWindowAttrib", "(JII)V", false);
        m.visitInsn(RETURN);
        return m;
    }
}

// SPDX-License-Identifier: GPL-3.0-only
package org.prismlauncher;

import java.lang.instrument.ClassFileTransformer;
import java.lang.instrument.Instrumentation;
import java.security.ProtectionDomain;

/** Install before Forge creates its first window. Foreground launches are untouched. */
public final class BackgroundAgent implements ClassFileTransformer {
    private final boolean demo;

    private BackgroundAgent(boolean demo) {
        this.demo = demo;
    }

    public static void premain(String args, Instrumentation instrumentation) throws Exception {
        String request = System.getProperty("niijima.automationDemo");
        if (request != null) AutomationDemo.install(request);
        if (!Boolean.getBoolean("niijima.background")) return;
        instrumentation.addTransformer(new BackgroundAgent(request != null));
    }

    @Override public byte[] transform(ClassLoader loader, String name, Class<?> type,
                                      ProtectionDomain domain, byte[] bytes) {
        if (!AutomationPatch.GLFW.equals(name) && !(demo && (AutomationPatch.CONNECTION.equals(name)
                || AutomationPatch.LISTENER.equals(name) || AutomationPatch.SERVER.equals(name)))) return null;
        try {
            return AutomationPatch.apply(name, bytes, demo);
        } catch (Throwable failure) {
            // The JVM ignores transformer exceptions. Never open an interactive window on failure.
            System.err.println("[Niijima] Cannot protect background automation: " + failure);
            Runtime.getRuntime().halt(125);
            return null;
        }
    }
}

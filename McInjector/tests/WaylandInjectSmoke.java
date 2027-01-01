import java.io.IOException;
import org.lwjgl.glfw.GLFW;
import org.lwjgl.opengl.GL11;
import org.lwjgl.opengl.GL;

/** Plain LWJGL 3 native Wayland window with NO Java agent, used to verify ptrace + dlopen injection. */
public final class WaylandInjectSmoke {
    public static void main(String[] args) throws IOException {
        if (!GLFW.glfwInit()) throw new IllegalStateException("glfwInit failed");
        GLFW.glfwWindowHint(GLFW.GLFW_CONTEXT_VERSION_MAJOR, 3);
        GLFW.glfwWindowHint(GLFW.GLFW_CONTEXT_VERSION_MINOR, 3);
        GLFW.glfwWindowHint(GLFW.GLFW_OPENGL_PROFILE, GLFW.GLFW_OPENGL_CORE_PROFILE);
        long window = GLFW.glfwCreateWindow(1024, 600, "Minecraft 1.21.4", 0, 0);
        if (window == 0) throw new IllegalStateException("glfwCreateWindow failed");
        GLFW.glfwMakeContextCurrent(window);
        GL.createCapabilities();
        GLFW.glfwSwapInterval(1);
        System.out.println("READY");
        System.out.flush();

        while (!GLFW.glfwWindowShouldClose(window)) {
            if (System.in.available() > 0) {
                int cmd = System.in.read();
                if (cmd == 'c') {
                    GLFW.glfwSetInputMode(window, GLFW.GLFW_CURSOR, GLFW.GLFW_CURSOR_DISABLED);
                } else if (cmd == 'u') {
                    GLFW.glfwSetInputMode(window, GLFW.GLFW_CURSOR, GLFW.GLFW_CURSOR_NORMAL);
                } else if (cmd == 'q') {
                    break;
                }
            }
            GL11.glClearColor(0.08f, 0.1f, 0.14f, 1.0f);
            GL11.glClear(GL11.GL_COLOR_BUFFER_BIT);
            GLFW.glfwSwapBuffers(window);
            GLFW.glfwPollEvents();
        }
        GLFW.glfwDestroyWindow(window);
        GLFW.glfwTerminate();
    }
}

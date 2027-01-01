import com.aoko.helper.CombatHelper;
import java.lang.classfile.ClassFile;
import java.lang.classfile.instruction.InvokeInstruction;
import java.io.InputStream;
import net.minecraft.client.player.ClientInput;
import net.minecraft.client.player.KeyboardInput;
import net.minecraft.world.entity.player.Input;
import net.minecraft.world.phys.Vec2;

// Uses the mapped game's real immutable Input and Vec2 classes, without a window.
public class MoveFixTest {
    static final class Keys extends KeyboardInput {
        Keys() { super(null); }
        void sample(Input keys, Vec2 vec) { keyPresses = keys; moveVector = vec; }
    }

    private final Keys keys = new Keys();
    public ClientInput input = keys;
    private boolean riding;
    public boolean isPassenger() { return riding; }

    private boolean apply(ClientInput sampled, float camera, float combat) {
        return CombatHelper.applyMoveFix(this, sampled, camera, combat);
    }
    private static native byte[] transform(byte[] original, boolean keyboard);

    private static void verify(String name, boolean keyboard) throws Exception {
        try (InputStream stream = MoveFixTest.class.getResourceAsStream("/net/minecraft/client/player/" + name + ".class")) {
            byte[] rewritten = transform(stream.readAllBytes(), keyboard);
            assert rewritten != null : name;
            var failures = ClassFile.of().verify(rewritten);
            assert failures.isEmpty() : failures;
            if (!keyboard) verifySyncOrder(rewritten);
        }
    }

    // Restoring at sendPosition is valid only after vanilla compared and sent
    // the sampled keys. The enclosing method changed between the two releases.
    private static void verifySyncOrder(byte[] player) {
        for (var method : ClassFile.of().parse(player).methods()) {
            String name = method.methodName().stringValue();
            if (!name.equals("tick") && !name.equals("sendChanges")) continue;
            boolean inputSync = false;
            for (var op : method.code().orElseThrow()) {
                if (!(op instanceof InvokeInstruction call)) continue;
                if (call.owner().asInternalName().endsWith("/ServerboundPlayerInputPacket"))
                    inputSync = true;
                if (call.name().equalsString("sendPosition")) {
                    assert inputSync : "input must be synced before restoring the sample";
                    System.out.println("Verified input sync before sendPosition in LocalPlayer." + name);
                    return;
                }
            }
        }
        throw new AssertionError("Missing position sync");
    }

    private void run() {
        for (int l = -1; l <= 1; ++l) for (int f = -1; f <= 1; ++f) {
            Input original = new Input(f > 0, f < 0, l > 0, l < 0, true, true, true);
            double length = Math.max(1, Math.hypot(l, f));
            Vec2 raw = new Vec2((float)(l / length), (float)(f / length));
            for (int delta = -360; delta <= 360; ++delta) {
                keys.sample(original, raw);
                assert apply(keys, 721, 721 + delta);
                Vec2 v = keys.getMoveVector();
                Input record = keys.keyPresses;
                assert record.equals(new Input(v.y > 0, v.y < 0, v.x > 0, v.x < 0, true, true, true));
                assert Math.abs(v.lengthSquared() - raw.lengthSquared()) < 1e-5;
                double yaw = Math.toRadians(delta);
                double x = v.x * Math.cos(yaw) - v.y * Math.sin(yaw);
                double z = v.y * Math.cos(yaw) + v.x * Math.sin(yaw);
                assert l == 0 && f == 0 || x * raw.x + z * raw.y >= Math.cos(Math.PI / 8) - 1e-5;
                CombatHelper.restoreMoveFix();
                assert keys.keyPresses == original && keys.getMoveVector() == raw;
            }
        }

        Input walk = new Input(true, false, false, false, false, false, false);
        keys.sample(walk, new Vec2(0, 1));
        assert !apply(new Keys(), 0, 90);
        assert !apply(keys, Float.NaN, 90);
        riding = true;
        assert !apply(keys, 0, 90);
        riding = false;
        assert apply(keys, 0, 90);
        assert keys.keyPresses.left();
        assert !apply(keys, 0, 90);
        keys.sample(Input.EMPTY, Vec2.ZERO);
        CombatHelper.restoreMoveFix();
        CombatHelper.restoreMoveFix();
        assert keys.keyPresses == Input.EMPTY && keys.getMoveVector() == Vec2.ZERO;
        keys.sample(walk, new Vec2(0, .35f));
        assert !apply(keys, 0, 90);
        assert keys.keyPresses == walk && keys.getMoveVector().y == .35f;
    }

    public static void main(String[] args) throws Exception {
        System.load(args[0]);
        verify("KeyboardInput", true);
        verify("LocalPlayer", false);
        new MoveFixTest().run();
        System.out.println("MoveFix: verified both classes and 6489 movement samples");
    }
}

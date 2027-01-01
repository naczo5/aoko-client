package com.aoko.helper;

import java.lang.reflect.Constructor;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.util.List;

/** Synchronous calls on the walking callback or the client drain. The bridge
 * resolves version-specific methods and holds the action claim through return. */
public final class CombatHelper {
    // 0 = refused, 1 = attack completed, 2 = attack completed but swing failed.
    // 26.3's animated swing stays in the version adapter (swing == null).
    public static int attack(Object controller, Object player, Object target,
                             Method attack, Method swing, Object hand)
            throws ReflectiveOperationException {
        if (controller == null || player == null || target == null || player == target ||
                attack == null || !attack.getDeclaringClass().isInstance(controller)) return 0;
        if (swing != null && !swing.getDeclaringClass().isInstance(player)) return 0;
        if (hand == null) {
            if (swing == null) return 0;
            swing.invoke(player);
        }
        attack.invoke(controller, player, target);
        if (hand != null && swing != null) {
            try {
                swing.invoke(player, hand);
            } catch (ReflectiveOperationException | RuntimeException failedSwing) {
                return 2;
            }
        }
        return 1;
    }

    // Occupancy can change while selecting a slot or rotating. Re-read the
    // placement volume in the same client task as vanilla useItemOn.
    public static Object place(Object world, Object volume, Method entities,
                               Object controller, Method use, Object player,
                               Object hand, Object hit) throws ReflectiveOperationException {
        if (world == null || volume == null || entities == null || controller == null ||
                use == null || player == null || hand == null || hit == null) return null;
        Object occupants = entities.invoke(world, null, volume);
        if (!(occupants instanceof List<?>) || !((List<?>) occupants).isEmpty()) return null;
        return use.invoke(controller, player, hand, hit);
    }

    // Modern KeyboardInput.tick finishes before vanilla decides sprint and travel.
    // Keep the sample through input sync (inside tick on 1.21.11, sendChanges
    // on 26.3). The bridge calls restoreMoveFix at sendPosition or cancellation.
    private static final int[] LEFT = {0, 1, 1, 1, 0, -1, -1, -1};
    private static CombatHelper mapping;
    private final Field playerInput, keys, vector, x, y;
    private final Field[] buttons;
    private final Method passenger;
    private final Constructor<?> newKeys, newVector;
    private Object keyboard, savedKeys, savedVector, writtenKeys, writtenVector;

    private CombatHelper(Class<?> player, Class<?> input) throws ReflectiveOperationException {
        playerInput = field(player, "field_3913", "input");
        passenger = passengerMethod(player);
        keys = field(input, "playerInput", "field_54155", "keyPresses");
        vector = field(input, "movementVector", "field_55868", "moveVector");
        Class<?> record = keys.getType(), vec = vector.getType();
        buttons = buttonFields(record);
        x = field(vec, "field_1343", "x");
        y = field(vec, "field_1342", "y");
        newKeys = record.getConstructor(boolean.class, boolean.class, boolean.class,
            boolean.class, boolean.class, boolean.class, boolean.class);
        newVector = vec.getConstructor(float.class, float.class);
    }

    private static Field[] buttonFields(Class<?> record) throws NoSuchFieldException {
        return new Field[] {
            field(record, "comp_3159", "forward"), field(record, "comp_3160", "backward"),
            field(record, "comp_3161", "left"), field(record, "comp_3162", "right"),
            field(record, "comp_3163", "jump"), field(record, "sneak", "comp_3164", "shift"),
            field(record, "comp_3165", "sprint")
        };
    }

    private static Object read(Object owner, String... names) throws ReflectiveOperationException {
        for (String name : names) {
            try {
                return owner.getClass().getMethod(name).invoke(owner);
            } catch (NoSuchMethodException ignored) { }
        }
        throw new NoSuchMethodException(names[0]);
    }

    private static Object stack(Object menu, int slot) throws ReflectiveOperationException {
        for (String name : new String[] {"method_7611", "getSlot"}) {
            try {
                Object entry = menu.getClass().getMethod(name, int.class).invoke(menu, slot);
                return read(entry, "getStack", "method_7677", "getItem");
            } catch (NoSuchMethodException ignored) { }
        }
        throw new NoSuchMethodException("getSlot");
    }

    // Only on the client drain, immediately before committing a SWAP. The
    // worker can be a tick behind, or several ticks into a visible inventory.
    public static boolean canSwapOffhand(Object player, Object menu, int slot,
                                         Object expected, boolean replace) {
        if (player == null || menu == null || expected == null || slot < 9 || slot > 44)
            return false;
        try {
            if (!Boolean.FALSE.equals(read(player, "method_6115", "isUsingItem")) ||
                !Boolean.FALSE.equals(read(player, "method_5624", "isSprinting")) ||
                !Boolean.FALSE.equals(read(player, "isSneaking", "method_5715", "isShiftKeyDown")))
                return false;
            Object input = field(player.getClass(), "field_3913", "input").get(player);
            Object keys = field(input.getClass(), "playerInput", "field_54155", "keyPresses").get(input);
            Field[] pressed = buttonFields(keys.getClass());
            for (int i = 0; i < 6; ++i) if (pressed[i].getBoolean(keys)) return false;

            Object cursor = read(menu, "getCursorStack", "method_34255", "getCarried");
            if (!Boolean.TRUE.equals(read(cursor, "method_7960", "isEmpty"))) return false;
            Object source = stack(menu, slot);
            if (!Boolean.FALSE.equals(read(source, "method_7960", "isEmpty")) ||
                    read(source, "method_7909", "getItem") != expected) return false;
            Object offhand = stack(menu, 45);
            if (Boolean.TRUE.equals(read(offhand, "method_7960", "isEmpty"))) return true;
            Object item = read(offhand, "method_7909", "getItem");
            return replace && item != null && item != expected;
        } catch (ReflectiveOperationException | RuntimeException unavailable) {
            return false;
        }
    }

    private static Field field(Class<?> type, String... names) throws NoSuchFieldException {
        for (String name : names) {
            for (Class<?> c = type; c != null; c = c.getSuperclass()) {
                try {
                    Field f = c.getDeclaredField(name);
                    f.setAccessible(true);
                    return f;
                } catch (NoSuchFieldException ignored) { }
            }
        }
        throw new NoSuchFieldException(names[0]);
    }

    private static Method passengerMethod(Class<?> type) throws NoSuchMethodException {
        for (String name : new String[] {"hasVehicle", "method_5765", "isPassenger"}) {
            try {
                return type.getMethod(name);
            } catch (NoSuchMethodException ignored) { }
        }
        throw new NoSuchMethodException("isPassenger");
    }

    public static boolean applyMoveFix(Object player, Object input, float camera, float combat) {
        if (player == null || input == null || !Float.isFinite(camera) || !Float.isFinite(combat))
            return false;
        if (mapping != null && mapping.keyboard != null) return false;
        try {
            if (mapping == null || !mapping.playerInput.getDeclaringClass().isInstance(player)
                    || !mapping.keys.getDeclaringClass().isInstance(input))
                mapping = new CombatHelper(player.getClass(), input.getClass());
            if (mapping.playerInput.get(player) != input || !Boolean.FALSE.equals(mapping.passenger.invoke(player)))
                return false;
            return mapping.correct(input, camera, combat);
        } catch (ReflectiveOperationException | RuntimeException unavailable) {
            restoreMoveFix();
            return false;
        }
    }

    private boolean correct(Object input, float camera, float combat) throws ReflectiveOperationException {
        Object record = keys.get(input), vec = vector.get(input);
        int left = axis(record, 2), forward = axis(record, 0);
        float scale = left != 0 && forward != 0 ? 0.70710678f : 1f;
        // Leave analog or externally modified samples alone.
        if (!(Math.abs(x.getFloat(vec) - left * scale) < 0.001f &&
              Math.abs(y.getFloat(vec) - forward * scale) < 0.001f)) return false;
        if (left == 0 && forward == 0) return true;

        // Positive X is left. A 90 degree turn to the right turns W into A.
        // Quantize once so the Input flags and normalized Vec2 agree.
        double angle = Math.atan2(left, forward) +
            Math.toRadians(((double) combat - camera) % 360.0);
        int step = Math.floorMod((int) Math.round(angle / (Math.PI / 4)), 8);
        int side = LEFT[step], ahead = LEFT[(step + 2) % 8];
        if (side == left && ahead == forward) return true;

        scale = side != 0 && ahead != 0 ? 0.70710678f : 1f;
        Object corrected = newKeys.newInstance(ahead > 0, ahead < 0, side > 0, side < 0,
            buttons[4].getBoolean(record), buttons[5].getBoolean(record), buttons[6].getBoolean(record));
        Object movement = newVector.newInstance(side * scale, ahead * scale);
        keyboard = input;
        savedKeys = record;
        savedVector = vec;
        writtenKeys = corrected;
        writtenVector = movement;
        keys.set(input, corrected);
        vector.set(input, movement);
        return true;
    }

    private int axis(Object record, int positive) throws IllegalAccessException {
        return (buttons[positive].getBoolean(record) ? 1 : 0) -
               (buttons[positive + 1].getBoolean(record) ? 1 : 0);
    }

    public static void restoreMoveFix() {
        CombatHelper m = mapping;
        if (m == null || m.keyboard == null) return;
        m.restore(m.keys, m.writtenKeys, m.savedKeys);
        m.restore(m.vector, m.writtenVector, m.savedVector);
        m.keyboard = m.savedKeys = m.savedVector = m.writtenKeys = m.writtenVector = null;
    }

    private void restore(Field field, Object written, Object saved) {
        try {
            if (field.get(keyboard) == written) field.set(keyboard, saved);
        } catch (IllegalAccessException | RuntimeException ignored) { }
    }
}

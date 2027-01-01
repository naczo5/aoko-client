package com.aoko.helper;

import java.lang.reflect.Method;
import java.util.ArrayList;
import java.util.List;

public final class CombatHelperTest {
    private final StringBuilder trace = new StringBuilder();
    private final List<Object> entities = new ArrayList<>();
    private boolean failSwing;

    public void attack(Object player, Object target) {
        assert this == player && target != player;
        trace.append("attack ");
    }

    public void swing() { trace.append("legacy "); }

    public void swing(Object hand) {
        if (failSwing) throw new IllegalStateException();
        trace.append("modern ");
    }

    public List<Object> entities(Object ignored, Object box) {
        assert ignored == null && box != null;
        trace.append("query ");
        return entities;
    }

    public Object use(Object player, Object hand, Object hit) {
        trace.append("use ");
        return hit;
    }

    private void expect(String events) {
        assert events.equals(trace.toString()) : trace.toString();
        trace.setLength(0);
    }

    // Intermediary names exercise the Fabric path without a game jar.
    public static final class Vec {
        final float field_1343, field_1342;
        public Vec(float x, float y) { field_1343 = x; field_1342 = y; }
    }

    public static final class Keys {
        final boolean comp_3159, comp_3160, comp_3161, comp_3162, comp_3163, comp_3164, comp_3165;
        public Keys(boolean f, boolean b, boolean l, boolean r, boolean jump, boolean sneak, boolean sprint) {
            comp_3159 = f; comp_3160 = b; comp_3161 = l; comp_3162 = r;
            comp_3163 = jump; comp_3164 = sneak; comp_3165 = sprint;
        }
    }

    private static final class Keyboard {
        Keys field_54155 = new Keys(true, false, false, false, true, false, true);
        Vec field_55868 = new Vec(0, 1);
    }

    private final Keyboard field_3913 = new Keyboard();
    public boolean method_5765() { return false; }

    private void checkMoveFix() {
        Keyboard input = field_3913;
        Keys original = input.field_54155;
        Vec vector = input.field_55868;
        assert !CombatHelper.applyMoveFix(this, new Object(), 0, 90);
        assert CombatHelper.applyMoveFix(this, input, 179, -91);
        Keys left = input.field_54155;
        assert left.comp_3161 && !left.comp_3159 && !left.comp_3160 && !left.comp_3162;
        assert left.comp_3163 && !left.comp_3164 && left.comp_3165;
        assert input.field_55868.field_1343 == 1 && input.field_55868.field_1342 == 0;
        CombatHelper.restoreMoveFix();
        assert input.field_54155 == original && input.field_55868 == vector;
        assert CombatHelper.applyMoveFix(this, input, 0, -90);
        assert input.field_54155.comp_3162;
        Keys override = new Keys(false, false, false, false, false, true, false);
        input.field_54155 = override;
        CombatHelper.restoreMoveFix();
        assert input.field_54155 == override && input.field_55868 == vector;
    }

    private boolean sprinting, sneaking, using;
    public boolean method_5624() { return sprinting; }
    public boolean method_5715() { return sneaking; }
    public boolean method_6115() { return using; }

    public static final class Stack {
        Object item;
        public boolean method_7960() { return item == null; }
        public Object method_7909() { return item; }
    }
    public static final class Slot {
        final Stack stack = new Stack();
        public Stack method_7677() { return stack; }
    }
    public static final class Menu {
        final Slot source = new Slot(), offhand = new Slot();
        final Stack cursor = new Stack();
        public Stack method_34255() { return cursor; }
        public Slot method_7611(int index) {
            if (index == 45) return offhand;
            if (index == 38) return source;
            throw new IndexOutOfBoundsException();
        }
    }

    private void checkOffhand() {
        Object totem = new Object(), shield = new Object();
        Menu menu = new Menu();
        menu.source.stack.item = totem;
        field_3913.field_54155 = new Keys(false, false, false, false, false, false, false);
        assert CombatHelper.canSwapOffhand(this, menu, 38, totem, true);
        menu.offhand.stack.item = shield;
        assert CombatHelper.canSwapOffhand(this, menu, 38, totem, true);
        assert !CombatHelper.canSwapOffhand(this, menu, 38, totem, false);
        menu.offhand.stack.item = totem;
        assert !CombatHelper.canSwapOffhand(this, menu, 38, totem, true);
        menu.offhand.stack.item = null;
        menu.source.stack.item = shield;
        assert !CombatHelper.canSwapOffhand(this, menu, 38, totem, true);
        assert CombatHelper.canSwapOffhand(this, menu, 38, shield, false);
        menu.source.stack.item = totem;
        menu.cursor.item = shield;
        assert !CombatHelper.canSwapOffhand(this, menu, 38, totem, true);
        menu.cursor.item = null;
        assert !CombatHelper.canSwapOffhand(this, menu, 45, totem, true);
        assert !CombatHelper.canSwapOffhand(this, menu, 9, totem, true);
        assert !CombatHelper.canSwapOffhand(this, new Object(), 38, totem, true);
        sprinting = true;
        assert !CombatHelper.canSwapOffhand(this, menu, 38, totem, true);
        sprinting = false;
        sneaking = true;
        assert !CombatHelper.canSwapOffhand(this, menu, 38, totem, true);
        sneaking = false;
        using = true;
        assert !CombatHelper.canSwapOffhand(this, menu, 38, totem, true);
        using = false;
        field_3913.field_54155 = new Keys(true, false, false, false, false, false, false);
        assert !CombatHelper.canSwapOffhand(this, menu, 38, totem, true);
    }

    public static void main(String[] args) throws Exception {
        CombatHelperTest game = new CombatHelperTest();
        game.checkMoveFix();
        game.checkOffhand();
        Class<?> type = CombatHelperTest.class;
        Method attack = type.getMethod("attack", Object.class, Object.class);
        Method old = type.getMethod("swing");
        Method modern = type.getMethod("swing", Object.class);
        Object hand = new Object(), target = new Object(), box = new Object();
        assert CombatHelper.attack(game, game, game, attack, old, null) == 0;
        game.expect("");
        assert CombatHelper.attack(game, game, target, attack, old, null) == 1;
        game.expect("legacy attack ");
        assert CombatHelper.attack(game, game, target, attack, modern, hand) == 1;
        game.expect("attack modern ");
        assert CombatHelper.attack(game, game, target, attack, null, hand) == 1;
        game.expect("attack ");
        game.failSwing = true;
        assert CombatHelper.attack(game, game, target, attack, modern, hand) == 2;
        game.expect("attack ");

        Method query = type.getMethod("entities", Object.class, Object.class);
        Method use = type.getMethod("use", Object.class, Object.class, Object.class);
        game.entities.add(new Object());
        assert CombatHelper.place(game, box, query, game, use, game, hand, target) == null;
        game.expect("query ");
        game.entities.clear();
        assert CombatHelper.place(game, box, query, game, use, game, hand, target) == target;
        game.expect("query use ");
        System.out.println("CombatHelper: all cases passed");
    }
}

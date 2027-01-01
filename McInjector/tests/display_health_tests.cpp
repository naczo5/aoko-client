// Native harness tests for display_health.h (display-side health extraction).

#include <cmath>
#include <cstdint>
#include <iostream>
#include <string>

#include "../src/main/cpp/display_health.h"

using namespace aoko::display_health;

static int g_failures = 0;

static void ExpectTrue(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << std::endl;
        ++g_failures;
    }
}

static void ExpectHealth(const std::string& input, float expected, const char* message) {
    const Result r = ParseExplicitHealthText(input);
    if (!r.valid || std::fabs(r.hp - expected) > 0.01f) {
        std::cerr << "FAIL: " << message << " input='" << input << "' valid="
                  << (r.valid ? 1 : 0) << " hp=" << r.hp << " expected=" << expected
                  << std::endl;
        ++g_failures;
    }
}

static void ExpectInvalid(const std::string& input, const char* message) {
    const Result r = ParseExplicitHealthText(input);
    if (r.valid) {
        std::cerr << "FAIL: " << message << " input='" << input << "' hp=" << r.hp
                  << std::endl;
        ++g_failures;
    }
}

static void TestExplicitLabels() {
    const std::string heart = "\xE2\x9D\xA4";
    const std::string solid = "\xE2\x99\xA5";
    const std::string empty = "\xE2\x99\xA1";
    ExpectHealth("HP 13", 13.0f, "HP prefix");
    ExpectHealth("HP: 7.5", 7.5f, "HP decimal");
    ExpectHealth("Health 9", 9.0f, "Health word");
    ExpectHealth("13 HP", 13.0f, "HP suffix");
    ExpectHealth("13HP", 13.0f, "HP suffix no space");
    ExpectHealth("hearts: 4", 8.0f, "hearts word prefix");
    ExpectHealth("4 hearts", 8.0f, "hearts word suffix");
    ExpectHealth("20 hearts", 40.0f, "explicit heart count remains converted");
    ExpectHealth(heart + " 6", 6.0f, "heart glyph prefix is HP-valued");
    ExpectHealth("6" + heart, 6.0f, "heart glyph suffix is HP-valued");
    ExpectHealth("6 " + solid, 6.0f, "solid heart glyph is HP-valued");
    ExpectHealth("7 " + empty, 7.0f, "outline heart glyph with number");
    ExpectHealth(heart + heart + heart, 6.0f, "repeated heart glyphs");
    ExpectHealth(solid + solid + solid + empty + empty + empty + empty + empty + empty + empty,
                 6.0f, "heart bar ignores empty outline hearts");
    ExpectHealth(empty + empty + empty + empty + empty + empty + empty + empty + empty + empty,
                 0.0f, "all-empty heart bar is 0 HP");
    ExpectHealth("\xC2\xA7" "c" + heart + " \xC2\xA7" "f6", 6.0f, "formatted label");
    ExpectHealth("20 HP", 20.0f, "full HP");
    ExpectHealth("0 HP", 0.0f, "zero HP");
    ExpectHealth("7/20 " + heart, 7.0f, "fraction before heart glyph");
    ExpectHealth("24/20 " + heart, 24.0f, "overheal absorption fraction before heart glyph");
    ExpectHealth("7.5 / 20 HP", 7.5f, "fraction before HP");
    ExpectHealth("3/10 hearts", 6.0f, "fraction before hearts");
    ExpectHealth("\xC2\xA7" "f7 \xC2\xA7" "4" + heart, 7.0f, "formatted 7 heart");
    const Result holo = ParseHologramHealthText("\xC2\xA7" "f_Ashveil_\n\xC2\xA7" "f7 \xC2\xA7" "4" + heart, "_Ashveil_");
    ExpectTrue(holo.valid && std::fabs(holo.hp - 7.0f) < 0.01f, "multiline hologram health");
    const Result holoElo = ParseHologramHealthText("_Ashveil_\n7 " + heart + "\n1500 Elo", "_Ashveil_");
    ExpectTrue(holoElo.valid && std::fabs(holoElo.hp - 7.0f) < 0.01f, "multiline hologram ignores trailing Elo line");
    const Result holoSplit = ParseHologramHealthText("_Ashveil_\n15\n" + heart, "_Ashveil_");
    ExpectTrue(!holoSplit.valid, "multiline hologram does not merge number across newline into heart");
}

static void TestExplicitRejects() {
    const std::string heart = "\xE2\x9D\xA4";
    ExpectInvalid("Steve", "plain name");
    ExpectInvalid("Steve123", "name digits");
    ExpectInvalid("Lv 100", "unrelated number");
    ExpectInvalid("HP", "label without value");
    ExpectInvalid("HP -5", "negative");
    ExpectInvalid("HP 99", "out of range HP");
    ExpectInvalid(heart + " 41", "out of range HP-valued heart label");
    ExpectInvalid("5/100 " + heart, "non-Minecraft RPG denominator rejected");
    ExpectInvalid("12/200 HP", "non-Minecraft HP denominator rejected");
    ExpectInvalid("50/20 " + heart, "out of range fraction numerator rejected instead of falling back to 20");
    ExpectInvalid("HP 12 " + heart + " 10", "conflicting units");
    ExpectInvalid(heart, "single decorative heart");
    ExpectInvalid("15\n" + heart, "number does not attach across newline");
}

static void TestPlayerBoundLabels() {
    const std::string heart = "\xE2\x9D\xA4";
    const Result team = ParsePlayerLabelHealth("[VIP] Steve " + heart + " 6", "Steve");
    ExpectTrue(team.valid && std::fabs(team.hp - 6.0f) < 0.01f, "team suffix HP-valued heart label");
    const Result teamPrefix = ParsePlayerLabelHealth("HP 15 [VIP] Steve", "Steve");
    ExpectTrue(teamPrefix.valid && std::fabs(teamPrefix.hp - 15.0f) < 0.01f, "team prefix HP");
    ExpectTrue(!ParsePlayerLabelHealth("Steve", "Steve").valid, "plain name is not health");
    ExpectTrue(!ParsePlayerLabelHealth("HP12", "HP12").valid, "player name HP12 is not health");
    ExpectTrue(!ParsePlayerLabelHealth("[Lv 100] Steve", "Steve").valid, "rank number ignored");
    const Result high = ParsePlayerLabelHealth(heart + " 20", "Steve");
    ExpectTrue(high.valid && std::fabs(high.hp - 20.0f) < 0.01f, "heart icon 20 remains 20 HP");
    ExpectTrue(!ParsePlayerLabelHealth(heart + " 41", "Steve").valid, "41 HP heart label rejected");
    const Result spoof = ParsePlayerLabelHealth(heart + " 5", "Steve", heart + " 5");
    ExpectTrue(!spoof.valid, "custom nickname health text is not health");
    const Result decorated = ParsePlayerLabelHealth("[VIP] " + heart + " 5 Steve " + heart + " 6",
                                                   "Steve", heart + " 5");
    ExpectTrue(decorated.valid && std::fabs(decorated.hp - 6.0f) < 0.01f,
               "team suffix still parsed after stripping custom nickname");
}

static void TestObjectiveHealth() {
    const std::string heart = "\xE2\x9D\xA4";
    const Result known = ResolveObjectiveHealth("health", heart, 14);
    ExpectTrue(known.valid && std::fabs(known.hp - 14.0f) < 0.01f, "health criterion uses HP");
    const Result namespaced = ResolveObjectiveHealth("minecraft:health", "Coins", 20);
    ExpectTrue(namespaced.valid && std::fabs(namespaced.hp - 20.0f) < 0.01f,
               "namespaced health criterion");
    ExpectTrue(!ResolveObjectiveHealth("health", heart, 99).valid, "health score bounded");
    ExpectTrue(!ResolveObjectiveHealth("health", heart, -1).valid, "negative score rejected");

    const Result hpLabel = ResolveObjectiveHealth("dummy", "HP", 7);
    ExpectTrue(hpLabel.valid && std::fabs(hpLabel.hp - 7.0f) < 0.01f, "dummy HP label");
    const Result heartLabel = ResolveObjectiveHealth("dummy", heart, 6);
    ExpectTrue(heartLabel.valid && std::fabs(heartLabel.hp - 6.0f) < 0.01f,
               "dummy heart icon label is HP-valued");
    ExpectTrue(ResolveObjectiveHealth("dummy", heart, 25).valid, "HP-valued heart score accepts 25");
    ExpectTrue(!ResolveObjectiveHealth("dummy", heart, 41).valid, "HP-valued heart score bounded");
    const Result explicitHearts = ResolveObjectiveHealth("dummy", "hearts", 20);
    ExpectTrue(explicitHearts.valid && std::fabs(explicitHearts.hp - 40.0f) < 0.01f,
               "explicit heart objective still converts to HP");
    ExpectTrue(!ResolveObjectiveHealth("dummy", "Coins", 5).valid, "unrelated objective");
    ExpectTrue(!ResolveObjectiveHealth("dummy", "HP 12", 5).valid,
               "objective label with digits rejected");
    ExpectTrue(ClassifyObjectiveLabel("[HP]") == OBJECTIVE_HP, "[HP] label");
    ExpectTrue(ClassifyObjectiveLabel("heart") == OBJECTIVE_HEARTS, "heart word");
    ExpectTrue(ClassifyObjectiveLabel("\xC2\xA7" "c" + heart) == OBJECTIVE_HP,
               "formatted heart icon label is HP-valued");
    ExpectTrue(ClassifyObjectiveLabel(heart + " HP") == OBJECTIVE_HP,
               "mixed heart+HP label is HP-valued");
    ExpectTrue(ClassifyObjectiveLabel("Player") == OBJECTIVE_NONE, "unrelated label");
}

static void TestObjectiveMixedAndEmojiLabels() {
    const std::string heart = "\xE2\x9D\xA4";
    const std::string solid = "\xE2\x99\xA5";
    const std::string beating = "\xF0\x9F\x92\x93";     // U+1F493
    const std::string sparkling = "\xF0\x9F\x92\x96";   // U+1F496
    const std::string blue = "\xF0\x9F\x92\x99";        // U+1F499
    const std::string green = "\xF0\x9F\x92\x9A";       // U+1F49A
    const std::string yellow = "\xF0\x9F\x92\x9B";      // U+1F49B
    const std::string purple = "\xF0\x9F\x92\x9C";      // U+1F49C
    const std::string black = "\xF0\x9F\x96\xA4";       // U+1F5A4
    const std::string orange = "\xF0\x9F\xA7\xA1";      // U+1F9E1

    ExpectTrue(ClassifyObjectiveLabel(heart + " HP") == OBJECTIVE_HP, "heart then HP");
    ExpectTrue(ClassifyObjectiveLabel("HP " + heart) == OBJECTIVE_HP, "HP then heart");
    ExpectTrue(ClassifyObjectiveLabel("Health " + solid) == OBJECTIVE_HP,
               "Health then solid heart");
    ExpectTrue(ClassifyObjectiveLabel(heart + " hearts") == OBJECTIVE_HEARTS,
               "heart then hearts");
    ExpectTrue(ClassifyObjectiveLabel("hearts " + heart) == OBJECTIVE_HEARTS,
               "hearts then heart");
    ExpectTrue(ClassifyObjectiveLabel(beating + " HP") == OBJECTIVE_HP,
               "beating heart emoji with HP");
    ExpectTrue(ClassifyObjectiveLabel("Health " + black) == OBJECTIVE_HP,
               "black heart emoji with Health");
    ExpectTrue(ClassifyObjectiveLabel(orange + " hearts") == OBJECTIVE_HEARTS,
               "orange heart emoji with hearts");
    ExpectTrue(ClassifyObjectiveLabel(beating) == OBJECTIVE_HP, "beating heart emoji alone");
    ExpectTrue(ClassifyObjectiveLabel(sparkling) == OBJECTIVE_HP, "sparkling heart emoji alone");
    ExpectTrue(ClassifyObjectiveLabel(blue) == OBJECTIVE_HP, "blue heart emoji alone");
    ExpectTrue(ClassifyObjectiveLabel(green) == OBJECTIVE_HP, "green heart emoji alone");
    ExpectTrue(ClassifyObjectiveLabel(yellow) == OBJECTIVE_HP, "yellow heart emoji alone");
    ExpectTrue(ClassifyObjectiveLabel(purple) == OBJECTIVE_HP, "purple heart emoji alone");
    ExpectTrue(ClassifyObjectiveLabel(black) == OBJECTIVE_HP, "black heart emoji alone");
    ExpectTrue(ClassifyObjectiveLabel(orange) == OBJECTIVE_HP, "orange heart emoji alone");

    ExpectTrue(ClassifyObjectiveLabel(heart + " Kills") == OBJECTIVE_NONE,
               "heart + Kills rejected");
    ExpectTrue(ClassifyObjectiveLabel(beating + " Kills") == OBJECTIVE_NONE,
               "emoji heart + Kills rejected");
    ExpectTrue(ClassifyObjectiveLabel("Wins") == OBJECTIVE_NONE, "Wins rejected");
    ExpectTrue(ClassifyObjectiveLabel("Balance") == OBJECTIVE_NONE, "Balance rejected");

    const Result emojiObjective = ResolveObjectiveHealth("dummy", sparkling + " HP", 18);
    ExpectTrue(emojiObjective.valid && std::fabs(emojiObjective.hp - 18.0f) < 0.01f,
               "emoji heart HP objective resolves");
    ExpectHealth(sparkling + " 12", 12.0f, "emoji heart explicit label");
}

static void TestObjectiveInternalNameFallback() {
    ExpectTrue(ClassifyHealthObjective("dummy", "", "health") == OBJECTIVE_HP,
               "objective name health fallback");
    const Result named = ResolveObjectiveHealth("dummy", "", 14, "health");
    ExpectTrue(named.valid && std::fabs(named.hp - 14.0f) < 0.01f,
               "objective name health resolves HP score");
    ExpectTrue(ClassifyHealthObjective("dummy", "", "hp") == OBJECTIVE_HP,
               "objective name hp fallback");
    ExpectTrue(ClassifyHealthObjective("dummy", "*", "health") == OBJECTIVE_HP,
               "symbol display falls back to objective name");
    ExpectTrue(ClassifyHealthObjective("dummy", "", "hearts") == OBJECTIVE_HEARTS,
               "objective name hearts fallback");
    const Result heartsNamed = ResolveObjectiveHealth("dummy", "", 7, "hearts");
    ExpectTrue(heartsNamed.valid && std::fabs(heartsNamed.hp - 14.0f) < 0.01f,
               "objective name hearts converts score");
    ExpectTrue(ClassifyHealthObjective("dummy", "", "heart") == OBJECTIVE_HEARTS,
               "objective name heart fallback");
    ExpectTrue(ClassifyHealthObjective("dummy", "", "kills") == OBJECTIVE_NONE,
               "unrelated objective internal name rejected");
    ExpectTrue(ClassifyHealthObjective("dummy", "Kills", "health") == OBJECTIVE_NONE,
               "explicit non-health title prevents internal name fallback");
    ExpectTrue(ClassifyHealthObjective("dummy", "Balance", "hp") == OBJECTIVE_NONE,
               "explicit balance title prevents internal name fallback");
    ExpectTrue(ClassifyHealthObjective("dummy", "\xE2\x9D\xA4 Kills", "health") == OBJECTIVE_NONE,
               "mixed heart + non-health title prevents internal name fallback");
    ExpectTrue(ClassifyHealthObjective("health", "", "kills") == OBJECTIVE_HP,
               "health criterion still wins");
    ExpectTrue(StripFormatting("\xF0\x9F\xA7") == "\xF0\x9F\xA7",
               "truncated UTF-8 trailing 0xA7 preserved");
}

static void TestRawHealthTrust() {
    // Agreeing raw and display HP stays trusted.
    RawHealthTrust trust;
    trust.observe(1, 20.0f, true, 20.0f, 0);
    ExpectTrue(trust.rawTrusted(1, 20.0f), "agreeing raw 20 with display 20 is trusted");
    ExpectTrue(!trust.worldSpoofed(), "agreeing display does not mark world spoofed");

    // Death transition (raw 1 -> display 0) and half-heart rounding (raw 1 -> display 2)
    // must not mark the whole world spoofed.
    trust.observe(1, 1.0f, true, 0.0f, 50);
    ExpectTrue(!trust.worldSpoofed(), "death transition raw 1 vs display 0 is not spoofed");
    trust.observe(1, 1.0f, true, 2.0f, 80);
    ExpectTrue(!trust.worldSpoofed(), "half-heart rounding raw 1 vs display 2 is not spoofed");

    // Raw pinned at 1.0 while display reports real health marks world spoofed.
    trust.observe(2, 1.0f, true, 20.0f, 100);
    ExpectTrue(trust.worldSpoofed(), "raw 1 with display 20 marks world spoofed");
    ExpectTrue(!trust.rawTrusted(2, 1.0f), "spoofed world rejects raw 1");
    trust.reset();
    ExpectTrue(!trust.worldSpoofed(), "reset clears world spoofed");
    ExpectTrue(trust.rawTrusted(2, 1.0f), "reset restores trust");

    // Sticky evidence survives later raw 1.0 with no display.
    trust.observe(3, 1.0f, true, 18.0f, 200);
    ExpectTrue(trust.worldSpoofed(), "raw 1 with display 18 marks world spoofed");
    trust.observe(3, 1.0f, false, 0.0f, 300);
    ExpectTrue(!trust.rawTrusted(3, 1.0f), "sticky spoof rejects later raw 1 without display");
    trust.reset();

    // Brief real 1 HP dip stays trusted; moving raw HP clears the pin timer.
    trust.observe(4, 20.0f, false, 0.0f, 0);
    trust.observe(4, 1.0f, false, 0.0f, 100);
    trust.observe(4, 1.0f, false, 0.0f, 600);
    ExpectTrue(trust.rawTrusted(4, 1.0f), "brief 1 HP dip stays trusted");
    trust.observe(4, 1.0f, false, 0.0f, 900);
    ExpectTrue(trust.rawTrusted(4, 1.0f), "pinned under 1000ms stays trusted");
    trust.observe(4, 6.0f, false, 0.0f, 1000);
    trust.observe(4, 1.0f, false, 0.0f, 1100);
    ExpectTrue(trust.rawTrusted(4, 1.0f), "timer clears when raw HP moves away from 1");

    // Pinned at 1.0 without display for >= 1000 ms becomes untrusted.
    trust.reset();
    trust.observe(5, 1.0f, false, 0.0f, 0);
    trust.observe(5, 1.0f, false, 0.0f, 500);
    ExpectTrue(trust.rawTrusted(5, 1.0f), "pinned before 1000ms remains trusted");
    trust.observe(5, 1.0f, false, 0.0f, 1000);
    ExpectTrue(!trust.rawTrusted(5, 1.0f), "pinned for 1000ms becomes untrusted");
    ExpectTrue(trust.rawTrusted(5, 8.0f), "raw HP above spoof range remains trusted");
    trust.observe(6, 5.0f, false, 0.0f, 1000);
    ExpectTrue(trust.rawTrusted(6, 5.0f), "other players stay trusted");
    trust.reset();
    ExpectTrue(trust.rawTrusted(5, 1.0f), "reset restores per-player trust");

    // Entry cap stays bounded.
    RawHealthTrust capped;
    for (std::size_t i = 0; i < kRawTrustMaxPlayers + 32; ++i) {
        capped.observe(1000 + (uint64_t)i, 10.0f, true, 10.0f, (uint64_t)i);
    }
    ExpectTrue(capped.trackedPlayerCount() <= kRawTrustMaxPlayers,
               "tracked players capped");

    // ChooseDisplayHealth honors rawTrusted.
    ExpectTrue(!ChooseDisplayHealth(Result(), Result(), true, 1.0f, false).valid,
               "untrusted raw HP is not used as fallback");
    const Result objective(true, 12.0f);
    const Result fromObjective = ChooseDisplayHealth(objective, Result(), true, 1.0f, false);
    ExpectTrue(fromObjective.valid && std::fabs(fromObjective.hp - 12.0f) < 0.01f,
               "untrusted raw HP does not override objective");
    const Result defaultTrusted = ChooseDisplayHealth(Result(), Result(), true, 1.0f);
    ExpectTrue(defaultTrusted.valid && std::fabs(defaultTrusted.hp - 1.0f) < 0.01f,
               "default raw trust keeps existing fallback");
    ExpectTrue(!ChooseDisplayHealth(Result(), Result(), true, NAN, false).valid,
               "untrusted non-finite raw HP rejected");
}

static void TestPrecedence() {
    const Result objective(true, 9.0f);
    const Result label(true, 12.0f);
    const Result chosen = ChooseDisplayHealth(objective, label, true, 20.0f);
    ExpectTrue(chosen.valid && std::fabs(chosen.hp - 9.0f) < 0.01f, "objective preferred");
    const Result fromLabel = ChooseDisplayHealth(Result(), label, true, 20.0f);
    ExpectTrue(fromLabel.valid && std::fabs(fromLabel.hp - 12.0f) < 0.01f, "label preferred");
    const Result fallback = ChooseDisplayHealth(Result(), Result(), true, 17.5f);
    ExpectTrue(fallback.valid && std::fabs(fallback.hp - 17.5f) < 0.01f, "JNI fallback");
    ExpectTrue(!ChooseDisplayHealth(Result(), Result(), false, 0.0f).valid, "no raw HP");
    ExpectTrue(!ChooseDisplayHealth(Result(), Result(), true, NAN).valid, "non-finite raw HP");
}

int main() {
    TestExplicitLabels();
    TestExplicitRejects();
    TestPlayerBoundLabels();
    TestObjectiveHealth();
    TestObjectiveMixedAndEmojiLabels();
    TestObjectiveInternalNameFallback();
    TestRawHealthTrust();
    TestPrecedence();

    if (g_failures != 0) {
        std::cerr << g_failures << " display_health test(s) failed" << std::endl;
        return 1;
    }
    std::cout << "All display_health_tests passed" << std::endl;
    return 0;
}

#include <iostream>
#include <string>
#include <vector>

#include "../src/main/cpp/block_esp_common.h"
#include "../src/main/cpp/json_config_reader.h"
#include "../src/main/cpp/bridge_capabilities.h"
#include "../src/main/cpp/screen_projection.h"

static int g_failures = 0;

static void ExpectTrue(bool condition, const char* message)
{
    if (!condition) {
        std::cerr << "FAIL: " << message << std::endl;
        ++g_failures;
    }
}

static void ExpectEqStr(const std::string& expected, const std::string& actual, const char* message)
{
    if (expected != actual) {
        std::cerr << "FAIL: " << message << " expected='" << expected << "' actual='" << actual << "'" << std::endl;
        ++g_failures;
    }
}

static void ExpectEqU32(unsigned int expected, unsigned int actual, const char* message)
{
    if (expected != actual) {
        std::cerr << "FAIL: " << message << " expected=" << expected << " actual=" << actual << std::endl;
        ++g_failures;
    }
}

static void TestNormalizeId()
{
    ExpectEqStr("diamond_ore", lc::BlockEspNormalizeId("minecraft:diamond_ore"), "namespaced id");
    ExpectEqStr("diamond_ore", lc::BlockEspNormalizeId("diamond_ore"), "bare path");
    ExpectEqStr("diamond_ore", lc::BlockEspNormalizeId("block.minecraft.diamond_ore"), "translation key");
    ExpectEqStr("diamond_ore", lc::BlockEspNormalizeId("  Minecraft:Diamond_Ore "), "trim + lowercase");
    ExpectEqStr("custom_block", lc::BlockEspNormalizeId("modid:custom_block"), "custom namespace");
    ExpectEqStr("", lc::BlockEspNormalizeId(""), "empty");
}

static void TestParseColor()
{
    // IM_COL32 default packing: r | g<<8 | b<<16 | a<<24
    unsigned int expectedCyan = (0x00u | (0xE5u << 8) | (0xFFu << 16) | (0xFFu << 24));
    ExpectEqU32(expectedCyan, lc::BlockEspParseColor("00E5FF"), "cyan parse");
    ExpectEqU32(lc::BlockEspDefaultColor(), lc::BlockEspParseColor("xyz"), "invalid color -> default");
    ExpectEqU32(lc::BlockEspDefaultColor(), lc::BlockEspParseColor("12345"), "wrong length -> default");

    unsigned int gold = (0xFFu | (0xD7u << 8) | (0x00u << 16) | (0xFFu << 24));
    ExpectEqU32(gold, lc::BlockEspParseColor("FFD700"), "gold parse");
}

static void TestParseTargets()
{
    auto t = lc::ParseBlockEspTargets("diamond_ore=00E5FF;gold_ore=FFD700");
    ExpectTrue(t.size() == 2, "two targets");
    if (t.size() == 2) {
        ExpectEqStr("diamond_ore", t[0].id, "target 0 id");
        ExpectEqStr("gold_ore", t[1].id, "target 1 id");
    }

    // Malformed entries skipped, dedupe by normalized id.
    auto t2 = lc::ParseBlockEspTargets("minecraft:diamond_ore=00E5FF;;garbage;=AABBCC;diamond_ore=FFFFFF");
    ExpectTrue(t2.size() == 1, "dedupe + skip malformed -> one target");
    if (!t2.empty()) {
        ExpectEqStr("diamond_ore", t2[0].id, "deduped id");
        unsigned int expectedCyan = (0x00u | (0xE5u << 8) | (0xFFu << 16) | (0xFFu << 24));
        ExpectEqU32(expectedCyan, t2[0].color, "first color wins");
    }

    auto t3 = lc::ParseBlockEspTargets("");
    ExpectTrue(t3.empty(), "empty string -> no targets");
}

static void TestParsesFromQuotedConfigValue()
{
    // The whole list is delivered as a quoted JSON string; SimpleJsonConfigReader must
    // return it intact (commas/semicolons/colons inside quotes are preserved).
    const std::string line =
        "{\"type\":\"config\",\"blockEspBlocks\":\"diamond_ore=00E5FF;gold_ore=FFD700\",\"blockEspRange\":6}";
    lc::SimpleJsonConfigReader reader(line);
    std::string raw = reader.GetString("blockEspBlocks");
    ExpectEqStr("diamond_ore=00E5FF;gold_ore=FFD700", raw, "quoted list survives reader");
    auto t = lc::ParseBlockEspTargets(raw);
    ExpectTrue(t.size() == 2, "parsed from config value");
}

static void TestCapabilitiesAdvertiseBlockEsp()
{
    const std::string legacy = lc::LegacyCapabilitiesJson();
    const std::string modern = lc::ModernCapabilitiesJson();
    ExpectTrue(legacy.find("\"blockesp\"") != std::string::npos, "legacy advertises blockesp module");
    ExpectTrue(modern.find("\"blockesp\"") != std::string::npos, "modern advertises blockesp module");
    ExpectTrue(legacy.find("\"blockespblocks\"") != std::string::npos, "legacy advertises blockespblocks setting");
    ExpectTrue(modern.find("\"blockespblocks\"") != std::string::npos, "modern advertises blockespblocks setting");
}

static void ExpectNear(float expected, float actual, const char* message)
{
    if (std::fabs(expected - actual) > 0.001f) {
        std::cerr << "FAIL: " << message << " expected=" << expected << " actual=" << actual << std::endl;
        ++g_failures;
    }
}

static void TestScreenProjection()
{
    lc::ScreenProjection result;
    ExpectTrue(lc::ConvertNdcProjectionToViewport(0.0, 0.0, 0.0, 1920, 1080, &result), "projection center is valid");
    ExpectNear(960.0f, result.x, "projection center x");
    ExpectNear(540.0f, result.y, "projection center y");

    ExpectTrue(lc::ConvertNdcProjectionToViewport(-1.0, 1.0, -1.0, 1920, 1080, &result), "projection top-left is valid");
    ExpectNear(0.0f, result.x, "projection top-left x");
    ExpectNear(0.0f, result.y, "projection top-left y");

    ExpectTrue(lc::ConvertNdcProjectionToViewport(1.0, -1.0, 1.0, 1920, 1080, &result), "projection bottom-right is valid");
    ExpectNear(1920.0f, result.x, "projection bottom-right x");
    ExpectNear(1080.0f, result.y, "projection bottom-right y");

    ExpectTrue(!lc::ConvertNdcProjectionToViewport(1.01, 0.0, 0.0, 1920, 1080, &result), "off-screen projection falls back");
    ExpectTrue(!lc::ConvertNdcProjectionToViewport(0.0, 0.0, 1.01, 1920, 1080, &result), "clipped projection falls back");
    ExpectTrue(!lc::ConvertNdcProjectionToViewport(NAN, 0.0, 0.0, 1920, 1080, &result), "invalid projection falls back");
}

static void TestCameraAngleProjection()
{
    float x = 0.0f, y = 0.0f;

    // Facing south (+Z): straight ahead is the viewport center.
    ExpectTrue(lc::ProjectCameraAnglesToViewport(0.0, 0.0, 10.0, 0.0f, 0.0f, 70.0f, 1920, 1080, 0.1f, &x, &y),
               "angle ahead projects");
    ExpectNear(960.0f, x, "angle ahead x");
    ExpectNear(540.0f, y, "angle ahead y");

    // Facing south, east (+X) is screen-left, not mirrored.
    ExpectTrue(lc::ProjectCameraAnglesToViewport(10.0, 0.0, 10.0, 0.0f, 0.0f, 70.0f, 1920, 1080, 0.1f, &x, &y),
               "angle east projects");
    ExpectTrue(x < 960.0f, "east point is left of center");
    float eastX = x;
    ExpectTrue(lc::ProjectCameraAnglesToViewport(-10.0, 0.0, 10.0, 0.0f, 0.0f, 70.0f, 1920, 1080, 0.1f, &x, &y),
               "angle west projects");
    ExpectTrue(x > 960.0f, "west point is right of center");
    ExpectNear(1920.0f - eastX, x, "left/right symmetry");

    // World up stays screen-up.
    ExpectTrue(lc::ProjectCameraAnglesToViewport(0.0, 10.0, 10.0, 0.0f, 0.0f, 70.0f, 1920, 1080, 0.1f, &x, &y),
               "angle above projects");
    ExpectTrue(y < 540.0f, "above point is above center");

    // Yaw 90 faces west; north (-Z) is screen-right.
    ExpectTrue(lc::ProjectCameraAnglesToViewport(-10.0, 0.0, -10.0, 90.0f, 0.0f, 70.0f, 1920, 1080, 0.1f, &x, &y),
               "angle yaw west projects");
    ExpectTrue(x > 960.0f, "north is right when facing west");

    // Looking down 30 degrees lifts a horizontal point above center.
    ExpectTrue(lc::ProjectCameraAnglesToViewport(0.0, 0.0, 10.0, 0.0f, 30.0f, 70.0f, 1920, 1080, 0.1f, &x, &y),
               "angle pitched down projects");
    ExpectTrue(y < 540.0f, "level point is above center when looking down");

    // Behind the camera and straight-down pitch stay finite/predictable.
    ExpectTrue(!lc::ProjectCameraAnglesToViewport(0.0, 0.0, -10.0, 0.0f, 0.0f, 70.0f, 1920, 1080, 0.1f, &x, &y),
               "point behind camera rejected");
    ExpectTrue(lc::ProjectCameraAnglesToViewport(0.0, -10.0, 1.0, 0.0f, 90.0f, 70.0f, 1920, 1080, 0.1f, &x, &y),
               "straight-down pitch projects");
    ExpectTrue(y < 540.0f, "south point is above center when looking straight down");

    // Angle projection agrees with the matrix pipeline used by the bridge.
    struct TestMatrix { float m[16]; };
    TestMatrix view, proj;
    const float yaw = 37.0f, pitch = -22.0f, fov = 70.0f;
    lc::BuildCameraViewMatrix(yaw, pitch, view);
    ExpectTrue(lc::BuildPerspectiveMatrix(fov, 16.0f / 9.0f, 0.05f, 1024.0f, proj), "perspective builds");
    float mx = 0.0f, my = 0.0f;
    ExpectTrue(lc::ProjectPointToViewport<float>(4.0, 1.5, 12.0, view, proj, 1920, 1080, 0.1f, &mx, &my),
               "matrix projection succeeds");
    ExpectTrue(lc::ProjectCameraAnglesToViewport(4.0, 1.5, 12.0, yaw, pitch, fov, 1920, 1080, 0.1f, &x, &y),
               "angle projection succeeds");
    ExpectNear(mx, x, "matrix and angle x agree");
    ExpectNear(my, y, "matrix and angle y agree");
}

int main()
{
    TestNormalizeId();
    TestParseColor();
    TestParseTargets();
    TestParsesFromQuotedConfigValue();
    TestCapabilitiesAdvertiseBlockEsp();
    TestScreenProjection();
    TestCameraAngleProjection();

    if (g_failures != 0) {
        std::cerr << "Native block-esp tests failed: " << g_failures << std::endl;
        return 1;
    }

    std::cout << "Native block-esp tests passed." << std::endl;
    return 0;
}

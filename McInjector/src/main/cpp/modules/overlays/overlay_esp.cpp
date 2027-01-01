#include "overlay_esp.h"
#include "overlay_effects.h"

#include "bedplates_icons.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace aoko {
namespace ui {

void DrawBlockEsp(ImDrawList* fg,
                  int winW, int winH,
                  const std::vector<EspBlockRenderData>& blocks,
                  const std::vector<lc::BlockEspTargetDef>& targets,
                  const EspBlockEspOptions& options,
                  const lc::HudLayout& hudLayout,
                  const Theme& uiTheme,
                  const EspProjectFn& project) {
    if (blocks.empty()) return;

    struct ColorAgg {
        unsigned int color;
        int count;
        double nearest;
        float nsx, nsy;
        bool hasScreen;
    };
    static thread_local std::vector<ColorAgg> aggs;
    aggs.clear();
    auto findAgg = [&](unsigned int col) -> ColorAgg& {
        for (auto& a : aggs) if (a.color == col) return a;
        aggs.push_back({ col, 0, 1e9, 0, 0, false });
        return aggs.back();
    };

    for (const auto& b : blocks) {
        ColorAgg& agg = findAgg(b.color);
        agg.count++;

        float csx = 0, csy = 0;
        bool ok = project(b.x, b.y, b.z, &csx, &csy);
        if (ok && b.dist < agg.nearest) {
            agg.nearest = b.dist;
            agg.nsx = csx;
            agg.nsy = csy;
            agg.hasScreen = true;
        }

        if (options.boxes) {
            if (options.mode3d) {
                DrawBox3D(fg, b.x, b.y, b.z, 0.5, 0.5, 0.5, winW, winH,
                          b.color, 0.09f, 1.5f, options.minBoxCorners, project);
            } else {
                BoxProjectionResult box = ProjectBox8(b.x, b.y, b.z, 0.5, 0.5, 0.5, project);
                if (ClampBoxProjection(box, winW, winH, options.minBoxCorners)) {
                    DrawBlockFrame(fg, ImVec2(box.minX, box.minY),
                                   ImVec2(box.maxX, box.maxY), b.color, 1.5f);
                }
            }
        }
    }

    if (options.tracers) {
        ImVec2 origin((float)winW * 0.5f, (float)winH);
        for (const auto& a : aggs) {
            if (!a.hasScreen) continue;
            fg->AddLine(origin, ImVec2(a.nsx, a.nsy), a.color, 1.4f);
        }
    }

    if (options.hud && !aggs.empty()) {
        auto prettyId = [&](unsigned int col) -> std::string {
            for (const auto& t : targets) if (t.color == col) {
                std::string s = t.id;
                for (char& ch : s) if (ch == '_') ch = ' ';
                if (!s.empty()) s[0] = (char)std::toupper((unsigned char)s[0]);
                return s;
            }
            return "Block";
        };

        const lc::HudElementLayout layout = hudLayout.Resolve(lc::ELEM_BLOCKESPLIST);
        const float s = layout.scale;
        const float font = ImGui::GetFontSize() * s;
        const float pad = 11.0f * s;
        const float rowH = font + 5.0f * s;
        const float labelSize = font * 0.94f;
        const float valueSize = font * 0.86f;
        const float swatch = font * 0.56f;
        struct Row {
            std::string name;
            char count[16];
            char distance[24];
        };
        static thread_local std::vector<Row> rows;
        rows.resize(aggs.size());
        float nameW = 0.0f, countW = 0.0f, distanceW = 0.0f;
        for (size_t i = 0; i < aggs.size(); ++i) {
            Row& row = rows[i];
            row.name = prettyId(aggs[i].color);
            snprintf(row.count, sizeof(row.count), "x%d", aggs[i].count);
            if (aggs[i].hasScreen) snprintf(row.distance, sizeof(row.distance), "%.0fm", aggs[i].nearest);
            else row.distance[0] = '\0';
            nameW = (std::max)(nameW, TextWidth(row.name.c_str(), labelSize));
            countW = (std::max)(countW, TextWidth(row.count, valueSize));
            distanceW = (std::max)(distanceW, TextWidth(row.distance, valueSize));
        }
        const float nameX = pad + swatch + 7.0f * s;
        const float countX = nameX + nameW + pad + countW;
        const float w = (std::max)(TextWidth("Block ESP", font) + 4.0f * pad,
                                   countX + pad + (distanceW > 0.0f ? pad + distanceW : 0.0f));
        const float h = 14.0f * s + rowH * (float)(rows.size() + 1);
        const ImVec2 tl = lc::HudElementPixelPos(layout, w, h, winW, winH);
        const float right = tl.x + w - pad;
        Panel(fg, uiTheme, tl, ImVec2(tl.x + w, tl.y + h), s);
        float y = tl.y + 8.0f * s;
        char count[16];
        snprintf(count, sizeof(count), "%d", (int)rows.size());
        Text(fg, ImVec2(tl.x + pad, y), "Block ESP", font, uiTheme.text);
        TextRight(fg, ImVec2(right, y), count, font, uiTheme.accent);
        for (size_t i = 0; i < rows.size(); ++i) {
            y += rowH;
            const float mid = y + rowH * 0.5f;
            fg->AddCircleFilled(ImVec2(tl.x + pad + swatch * 0.5f, mid), swatch * 0.5f, aggs[i].color);
            Text(fg, ImVec2(tl.x + nameX, mid - labelSize * 0.5f), rows[i].name.c_str(),
                 labelSize, uiTheme.text);
            TextRight(fg, ImVec2(tl.x + countX, mid - valueSize * 0.5f), rows[i].count,
                      valueSize, uiTheme.textDim);
            TextRight(fg, ImVec2(right, mid - valueSize * 0.5f), rows[i].distance,
                      valueSize, uiTheme.textDim);
        }
    }
}

EspBoxRect ComputeEspBoxRect(double centerX, double centerY, double centerZ, double half,
                             bool hasCachedRect,
                             float cachedMinX, float cachedMinY,
                             float cachedMaxX, float cachedMaxY,
                             int winW, int winH, int minCorners,
                             const EspProjectFn& project) {
    EspBoxRect out;
    BoxProjectionResult box;
    if (hasCachedRect) {
        box.minX = cachedMinX;
        box.minY = cachedMinY;
        box.maxX = cachedMaxX;
        box.maxY = cachedMaxY;
        box.projectedCorners = 8;
    } else {
        box = ProjectBox8(centerX, centerY, centerZ, half, half, half, project);
    }
    if (!ClampBoxProjection(box, winW, winH, minCorners)) return out;
    out.minX = box.minX;
    out.minY = box.minY;
    out.maxX = box.maxX;
    out.maxY = box.maxY;
    out.valid = true;
    return out;
}

bool DrawBox3D(ImDrawList* fg,
               double centerX, double centerY, double centerZ,
               double halfX, double halfY, double halfZ,
               int winW, int winH,
               ImU32 lineColor, float fillAlpha, float thickness,
               int minCorners,
               const EspProjectFn& project,
               EspBoxRect* outBounds) {
    if (!fg || !project || winW <= 0 || winH <= 0) return false;
    const BoxCorners8Result c = ProjectBoxCorners8(centerX, centerY, centerZ, halfX, halfY, halfZ, project);
    if (c.projectedCorners < minCorners) return false;

    const float minXGuard = -(float)winW;
    const float maxXGuard = (float)winW * 2.0f;
    const float minYGuard = -(float)winH;
    const float maxYGuard = (float)winH * 2.0f;
    auto sane = [&](int i) {
        return c.valid[i] && c.x[i] >= minXGuard && c.x[i] <= maxXGuard &&
               c.y[i] >= minYGuard && c.y[i] <= maxYGuard;
    };

    bool anyOnScreen = false;
    for (int i = 0; i < 8; ++i) {
        if (sane(i) && c.x[i] >= 0.0f && c.x[i] <= (float)winW &&
            c.y[i] >= 0.0f && c.y[i] <= (float)winH) {
            anyOnScreen = true;
            break;
        }
    }
    if (!anyOnScreen) return false;

    if (fillAlpha > 0.0f) {
        const ImU32 fillCol = ScaleAlpha(lineColor, fillAlpha);
        static const int kFaces[6][4] = {
            {0, 1, 2, 3}, {4, 5, 6, 7},
            {0, 1, 5, 4}, {3, 2, 6, 7},
            {0, 3, 7, 4}, {1, 2, 6, 5}
        };
        for (int f = 0; f < 6; ++f) {
            const int a = kFaces[f][0], b = kFaces[f][1], d = kFaces[f][2], e = kFaces[f][3];
            if (sane(a) && sane(b) && sane(d) && sane(e)) {
                fg->AddQuadFilled(ImVec2(c.x[a], c.y[a]), ImVec2(c.x[b], c.y[b]),
                                  ImVec2(c.x[d], c.y[d]), ImVec2(c.x[e], c.y[e]),
                                  fillCol);
            }
        }
    }

    static const int kEdges[12][2] = {
        {0, 1}, {1, 2}, {2, 3}, {3, 0},
        {4, 5}, {5, 6}, {6, 7}, {7, 4},
        {0, 4}, {1, 5}, {2, 6}, {3, 7}
    };
    int drawnEdges = 0;
    for (int e = 0; e < 12; ++e) {
        const int a = kEdges[e][0], b = kEdges[e][1];
        if (sane(a) && sane(b)) {
            fg->AddLine(ImVec2(c.x[a], c.y[a]), ImVec2(c.x[b], c.y[b]), lineColor, thickness);
            ++drawnEdges;
        }
    }

    if (outBounds) {
        int saneCount = 0;
        float minX = 0.0f, minY = 0.0f, maxX = 0.0f, maxY = 0.0f;
        for (int i = 0; i < 8; ++i) {
            if (!sane(i)) continue;
            if (saneCount == 0) {
                minX = maxX = c.x[i];
                minY = maxY = c.y[i];
            } else {
                if (c.x[i] < minX) minX = c.x[i];
                if (c.y[i] < minY) minY = c.y[i];
                if (c.x[i] > maxX) maxX = c.x[i];
                if (c.y[i] > maxY) maxY = c.y[i];
            }
            ++saneCount;
        }
        BoxProjectionResult bounds = { minX, minY, maxX, maxY, saneCount };
        if (saneCount > 0 && ClampBoxProjection(bounds, winW, winH, minCorners)) {
            outBounds->minX = bounds.minX;
            outBounds->minY = bounds.minY;
            outBounds->maxX = bounds.maxX;
            outBounds->maxY = bounds.maxY;
            outBounds->valid = true;
        } else {
            outBounds->valid = false;
        }
    }
    return drawnEdges > 0;
}

void DrawChestEspBox(ImDrawList* fg, const OverlayTheme& theme,
                     float minX, float minY, float maxX, float maxY,
                     double dist, bool truncateGradient) {
    float t = (std::min)((float)(dist / 40.0), 1.0f);
    ImU32 boxColor = OverlayThemeAccentForDistance(theme, t, truncateGradient);
    DrawBlockFrame(fg, ImVec2(minX, minY), ImVec2(maxX, maxY), boxColor, 1.5f);
}

void DrawChestEspBox3D(ImDrawList* fg, const OverlayTheme& theme,
                       double centerX, double centerY, double centerZ,
                       double half, int winW, int winH, int minCorners,
                       double dist, bool truncateGradient,
                       const EspProjectFn& project) {
    float t = (std::min)((float)(dist / 40.0), 1.0f);
    ImU32 boxColor = OverlayThemeAccentForDistance(theme, t, truncateGradient);
    DrawBox3D(fg, centerX, centerY, centerZ, half, half, half,
              winW, winH, boxColor, 0.09f, 1.5f, minCorners, project);
}

void DrawBedPlates(ImDrawList* fg,
                   int winW, int winH,
                   const std::vector<EspBedPlateRenderData>& plates,
                   bool showDistance,
                   const OverlayTheme& theme,
                   const EspProjectFn& project) {
    if (plates.empty()) return;
    const Theme uiTheme = BuildOverlayUiTheme(theme);
    const float font = ImGui::GetFontSize() * 0.9f;
    const float swatch = font * 0.55f;
    const float gap = font * 0.55f;
    const float pad = font * 0.6f;
    static const std::string fallback = "red_bed";

    for (const auto& plate : plates) {
        float sx = 0, sy = 0;
        if (!project((double)plate.x + 0.5, (double)plate.y + 1.2, (double)plate.z + 0.5,
                     &sx, &sy)) {
            continue;
        }

        // Keep the material swatches and distance on one baseline. Short labels
        // work on both render backends without registering item textures.
        char distance[24] = {};
        if (showDistance) snprintf(distance, sizeof(distance), "%.0fm", plate.dist);
        struct Material {
            std::string label;
            ImU32 color;
            float width;
        };
        static thread_local std::vector<Material> materials;
        materials.resize((std::max)((size_t)1, plate.blocks.size()));
        float width = 2.0f * pad;
        for (size_t i = 0; i < materials.size(); ++i) {
            Material& m = materials[i];
            const std::string& id = plate.blocks.empty() ? fallback : plate.blocks[i];
            m.label = lc::BedPlateShortLabel(id);
            m.color = lc::BedPlateIconColorForId(id);
            m.width = swatch + 3.0f + TextWidth(m.label.c_str(), font);
            width += m.width + (i ? gap : 0.0f);
        }
        if (showDistance) width += gap + TextWidth(distance, font);
        const float height = font + 10.0f;
        const ImVec2 tl(std::floor(sx - width * 0.5f), std::floor(sy - height));
        Panel(fg, uiTheme, tl, ImVec2(tl.x + width, tl.y + height), 0.65f);
        float x = tl.x + pad;
        for (const auto& m : materials) {
            const ImVec2 center(x + swatch * 0.5f, tl.y + height * 0.5f);
            fg->AddCircleFilled(center, swatch * 0.5f + 1.0f, WithAlpha(uiTheme.text, 72));
            fg->AddCircleFilled(center, swatch * 0.5f, m.color);
            Text(fg, ImVec2(x + swatch + 3.0f, tl.y + 5.0f), m.label.c_str(), font, uiTheme.text);
            x += m.width + gap;
        }
        if (showDistance)
            Text(fg, ImVec2(x, tl.y + 5.0f), distance, font, Mix(uiTheme.accent, uiTheme.text, 0.3f));
    }
}

void DrawFireballWarning(ImDrawList* fg,
                         int winW, int winH,
                         const OverlayTheme& theme,
                         bool drawBox, bool drawArrow,
                         const std::vector<FireballTarget>& targets,
                         double camX, double camZ, float camYaw,
                         const EspProjectFn& project,
                         bool mode3d) {
    const ImU32 warnBox = IM_COL32(255, 80, 60, 255);
    const ImU32 warnFill = IM_COL32(255, 80, 60, 28);
    const ImU32 warnText = IM_COL32(255, 120, 90, 255);
    const float cx = (float)winW * 0.5f;
    const float cy = (float)winH * 0.5f;
    const float edgeRadius = (std::min)(winW, winH) * 0.38f;
    const float radToDeg = 57.29577951308232f;
    for (const auto& rec : targets) {
        float feetX = 0, feetY = 0, headX = 0, headY = 0;
        bool projected = project(rec.x, rec.y, rec.z, &feetX, &feetY) &&
            project(rec.x, rec.y + 1.8, rec.z, &headX, &headY);
        const bool onScreen = projected && feetX >= -50.0f && feetX <= (float)winW + 50.0f &&
            feetY >= -50.0f && feetY <= (float)winH + 50.0f;

        if (drawBox && onScreen) {
            float bodyX = (feetX + headX) * 0.5f;
            float labelTopY = 0.0f;
            bool drewBox = false;
            if (mode3d) {
                EspBoxRect bounds;
                if (DrawBox3D(fg, rec.x, rec.y + 0.9, rec.z, 0.35, 0.95, 0.35,
                              winW, winH, warnBox, 0.08f, 2.0f, 4, project, &bounds) && bounds.valid) {
                    bodyX = (bounds.minX + bounds.maxX) * 0.5f;
                    labelTopY = bounds.minY;
                    drewBox = true;
                }
            }
            if (!drewBox) {
                float rawH = std::fabs(feetY - headY);
                float boxH = (std::max)(48.0f, (std::min)(160.0f, rawH));
                float boxW = (std::max)(22.0f, boxH * 0.45f);
                float centerY = (feetY + headY) * 0.5f;
                ImVec2 bMin(bodyX - boxW * 0.5f, centerY - boxH * 0.5f);
                ImVec2 bMax(bodyX + boxW * 0.5f, centerY + boxH * 0.5f);
                fg->AddRectFilled(bMin, bMax, warnFill, 0.0f);
                fg->AddRect(bMin, bMax, warnBox, 0.0f, 0, 2.0f);
                labelTopY = bMin.y;
            }
            char label[96];
            snprintf(label, sizeof(label), "%s  %.0fm FIREBALL!",
                     rec.name ? rec.name : "", rec.dist);
            ImVec2 labelSz = ImGui::CalcTextSize(label);
            float lx = (std::max)(4.0f, (std::min)(bodyX - labelSz.x * 0.5f,
                                                   (float)winW - labelSz.x - 4.0f));
            float ly = (std::max)(4.0f, labelTopY - labelSz.y - 6.0f);
            fg->AddText(ImVec2(lx + 1, ly + 1), theme.moduleTextShadow, label);
            fg->AddText(ImVec2(lx, ly), warnText, label);
        }

        if (drawArrow) {
            if (onScreen) {
                fg->AddLine(ImVec2(cx, (float)winH - 12.0f),
                            ImVec2((feetX + headX) * 0.5f, (feetY + headY) * 0.5f),
                            IM_COL32(255, 110, 80, 170), 1.5f);
            }
            double toX = rec.x - camX;
            double toZ = rec.z - camZ;
            float targetYaw = (float)(std::atan2(-toX, toZ) * radToDeg);
            float delta = targetYaw - camYaw;
            while (delta > 180.0f) delta -= 360.0f;
            while (delta < -180.0f) delta += 360.0f;
            float ang = delta * 3.14159265358979f / 180.0f;
            float ax = cx + std::sin(ang) * edgeRadius;
            float ay = cy - std::cos(ang) * edgeRadius;
            // Triangle pointing outward.
            float sz = 10.0f;
            float dx = std::sin(ang), dy = -std::cos(ang);
            float px = -dy, py = dx;
            ImVec2 tip(ax + dx * sz, ay + dy * sz);
            ImVec2 left(ax - dx * sz * 0.6f + px * sz * 0.7f,
                        ay - dy * sz * 0.6f + py * sz * 0.7f);
            ImVec2 right(ax - dx * sz * 0.6f - px * sz * 0.7f,
                         ay - dy * sz * 0.6f - py * sz * 0.7f);
            fg->AddTriangleFilled(tip, left, right, IM_COL32(255, 90, 65, 235));
            fg->AddTriangle(tip, left, right, IM_COL32(255, 200, 180, 255), 1.5f);
        }
    }
}

void DrawTntTimer(ImDrawList* bg,
                  int winW, int winH,
                  const std::vector<EspTntRenderData>& tnts,
                  const TntTimerOptions& options,
                  const EspProjectFn& project) {
    for (const auto& tnt : tnts) {
        float sx = 0.0f, sy = 0.0f;
        if (!project(tnt.x, tnt.y, tnt.z, &sx, &sy)) continue;
        if (options.cullToViewport &&
            !(sx >= -50.0f && sx <= (float)winW + 50.0f &&
              sy >= -50.0f && sy <= (float)winH + 50.0f)) {
            continue;
        }
        const uint64_t age = tnt.sampleMs && options.now > tnt.sampleMs ? options.now - tnt.sampleMs : 0;
        const float seconds = tnt.fuseSeconds - (float)(std::min)(age, uint64_t(50)) * 0.001f;
        DrawFuse(bg, options.theme, ImVec2(sx, sy), (std::max)(0.0f, seconds), options.pulse);
    }
}

void DrawBetaOverlays(ImDrawList* fg, ImDrawList* bg,
                      int winW, int winH,
                      const Theme& uiTheme,
                      const BetaOverlayInput& input,
                      const EspProjectFn& project) {
    if (input.trajectoryActive && input.trajectoryPoints) {
        DrawTrajectory(bg, uiTheme, *input.trajectoryPoints,
                       input.trajectoryHitBlock, input.trajectoryImpact, project,
                       input.trajectoryGlow * 0.01f, (float)ImGui::GetTime());
    }
    if (input.murderTags && !input.murderTags->empty()) {
        DrawMurderTags(fg, winW, *input.murderTags, project);
    }
    if (input.breakTags && !input.breakTags->empty()) {
        DrawBreakTags(fg, *input.breakTags, project);
    }
}

void DrawRadar(ImDrawList* fg,
               int winW, int winH,
               const std::vector<EspPlayerRenderData>& players,
               double camX, double camZ, float camYaw,
               const lc::HudLayout& hudLayout,
               const Theme& uiTheme,
               float radiusBlocks) {
    if (!fg || winW <= 0 || winH <= 0) return;
    const float safeRadius = (radiusBlocks > 4.0f) ? radiusBlocks : 64.0f;
    const float degToRad = 0.017453292519943295f;
    const float angle = (camYaw + 180.0f) * degToRad;
    if (!std::isfinite(angle)) return;

    const lc::HudElementLayout layout = hudLayout.Resolve(lc::ELEM_RADAR);
    const float scale = layout.scale;
    const float size = 148.0f * scale;
    const ImVec2 tl = lc::HudElementPixelPos(layout, size, size, winW, winH);
    const ImVec2 br(tl.x + size, tl.y + size);
    const float font = (std::min)(ImGui::GetFontSize(), 20.0f) * scale;
    const float headerH = font + 10.0f * scale;
    const float bodyTop = tl.y + headerH;
    const float cx = tl.x + size * 0.5f;
    const float cy = bodyTop + (size - headerH) * 0.5f;
    const float plotR = (size - headerH) * 0.5f - 7.0f * scale;
    const float padX = 11.0f * scale;
    const float titleY = tl.y + 8.0f * scale;
    Panel(fg, uiTheme, tl, br, scale);
    Text(fg, ImVec2(tl.x + padX, titleY), "Radar", font, uiTheme.text);

    const ImU32 gridCol = WithAlpha(uiTheme.textDim, 44);
    const ImVec2 center(cx, cy);
    fg->AddCircle(center, plotR, gridCol);
    fg->AddCircle(center, plotR * 0.5f, gridCol);
    fg->AddLine(ImVec2(cx - plotR, cy), ImVec2(cx + plotR, cy), gridCol);
    fg->AddLine(ImVec2(cx, cy - plotR), ImVec2(cx, cy + plotR), gridCol);

    const float sine = std::sin(angle);
    const float cosine = std::cos(angle);
    const float maxDistSq = safeRadius * safeRadius;
    int shown = 0;

    for (const auto& p : players) {
        const double dx = p.x - camX;
        const double dz = p.z - camZ;
        const double distSq = dx * dx + dz * dz;
        if (!std::isfinite(distSq) || distSq >= (double)maxDistSq) continue;

        const float fx = (float)dx;
        const float fz = (float)dz;
        const float rotatedX = fz * sine + fx * cosine;
        const float rotatedY = fz * cosine - fx * sine;
        const float px = cx + (rotatedX / safeRadius) * plotR;
        const float py = cy + (rotatedY / safeRadius) * plotR;
        const float margin = 5.0f * scale;
        const float clampedX = (std::max)(tl.x + margin, (std::min)(px, br.x - margin));
        const float clampedY = (std::max)(bodyTop + margin, (std::min)(py, br.y - margin));

        const float distT = (std::min)(1.0f, (float)(std::sqrt(distSq) / (double)safeRadius));
        const ImU32 dotCol = distT < 0.25f ? IM_COL32(255, 95, 75, 240)
                                           : WithAlpha(uiTheme.accent, 235);
        fg->AddCircleFilled(ImVec2(clampedX, clampedY), 3.0f * scale, dotCol, 10);
        fg->AddCircle(ImVec2(clampedX, clampedY), 3.0f * scale, IM_COL32(0, 0, 0, 170), 10, 1.0f);
        shown++;
    }

    char countBuf[16];
    snprintf(countBuf, sizeof(countBuf), "%d", shown);
    TextRight(fg, ImVec2(br.x - padX, titleY), countBuf, font, uiTheme.accent);

    // Local player arrow pointing straight up.
    const float sz = 4.5f * scale;
    fg->AddTriangleFilled(ImVec2(cx, cy - sz),
                          ImVec2(cx - sz * 0.72f, cy + sz * 0.8f),
                          ImVec2(cx + sz * 0.72f, cy + sz * 0.8f),
                          uiTheme.text);
}

void DrawPlayerEsp(ImDrawList* fg,
                   int winW, int winH,
                   const std::vector<EspPlayerRenderData>& players,
                   const Theme& uiTheme,
                   const EspProjectFn& project,
                   bool mode3d) {
    if (!fg || players.empty() || winW <= 0 || winH <= 0) return;

    const ImU32 boxFill = WithAlpha(uiTheme.accent, 28);
    const ImU32 boxBorder = WithAlpha(uiTheme.accent, 225);

    for (const auto& p : players) {
        EspBoxRect bounds;
        if (mode3d) {
            if (!DrawBox3D(fg, p.x, p.y + 0.9, p.z, 0.35, 0.95, 0.35,
                           winW, winH, boxBorder, 0.08f, 1.5f, 4, project, &bounds)) {
                continue;
            }
        } else {
            BoxProjectionResult box = ProjectBox8(p.x, p.y + 0.9, p.z, 0.35, 0.95, 0.35, project);
            if (!ClampBoxProjection(box, winW, winH, 4)) continue;

            const ImVec2 bMin(box.minX, box.minY);
            const ImVec2 bMax(box.maxX, box.maxY);
            fg->AddRectFilled(bMin, bMax, boxFill, 0.0f);
            DrawBlockFrame(fg, bMin, bMax, boxBorder, 1.5f);
            bounds.minX = box.minX;
            bounds.minY = box.minY;
            bounds.maxX = box.maxX;
            bounds.maxY = box.maxY;
            bounds.valid = true;
        }

        if (p.healthValid && bounds.valid) {
            const float hpFrac = (std::max)(0.0f, (std::min)(1.0f, p.health / 20.0f));
            const float barW = 2.5f;
            const float barX = bounds.minX - 5.0f;
            const float h = bounds.maxY - bounds.minY;
            if (h >= 6.0f && barX >= 0.0f) {
                fg->AddRectFilled(ImVec2(barX - 1.0f, bounds.minY - 1.0f),
                                  ImVec2(barX + barW + 1.0f, bounds.maxY + 1.0f),
                                  IM_COL32(0, 0, 0, 170), 0.0f);
                const ImU32 hpCol = hpFrac >= 0.6f ? IM_COL32(80, 235, 130, 245)
                                  : hpFrac >= 0.3f ? IM_COL32(250, 195, 65, 245)
                                                   : IM_COL32(255, 85, 75, 245);
                const float fillTop = bounds.maxY - h * hpFrac;
                fg->AddRectFilled(ImVec2(barX, fillTop),
                                  ImVec2(barX + barW, bounds.maxY),
                                  hpCol, 0.0f);
            }
        }
    }
}

void DrawPointers(ImDrawList* fg,
                  int winW, int winH,
                  const std::vector<EspPlayerRenderData>& players,
                  double camX, double camZ, float camYaw,
                  const Theme& uiTheme,
                  float maxRange,
                  float skipWithinDeg) {
    if (!fg || players.empty() || winW <= 0 || winH <= 0) return;

    const float cx = (float)winW * 0.5f;
    const float cy = (float)winH * 0.5f;
    const float edgeRadius = (std::min)(winW, winH) * 0.22f;
    const float radToDeg = 57.29577951308232f;
    const float degToRad = 0.017453292519943295f;
    const float maxRangeSq = maxRange * maxRange;

    for (const auto& p : players) {
        const double toX = p.x - camX;
        const double toZ = p.z - camZ;
        const double distSq = toX * toX + toZ * toZ;
        if (!std::isfinite(distSq) || distSq < 0.25 || distSq > (double)maxRangeSq) continue;

        const float targetYaw = (float)(std::atan2(-toX, toZ) * radToDeg);
        float delta = targetYaw - camYaw;
        while (delta > 180.0f) delta -= 360.0f;
        while (delta < -180.0f) delta += 360.0f;
        if (std::fabs(delta) < skipWithinDeg) continue;

        const float ang = delta * degToRad;
        const float dx = std::sin(ang);
        const float dy = -std::cos(ang);
        const float px = -dy;
        const float py = dx;
        const float ax = cx + dx * edgeRadius;
        const float ay = cy + dy * edgeRadius;

        const float sz = 8.5f;
        const ImVec2 tip(ax + dx * sz, ay + dy * sz);
        const ImVec2 left(ax - dx * sz * 0.65f + px * sz * 0.65f,
                          ay - dy * sz * 0.65f + py * sz * 0.65f);
        const ImVec2 right(ax - dx * sz * 0.65f - px * sz * 0.65f,
                           ay - dy * sz * 0.65f - py * sz * 0.65f);

        const float t = (std::min)(1.0f, (float)(std::sqrt(distSq) / (double)maxRange));
        const ImU32 fillCol = t < 0.25f ? IM_COL32(255, 95, 75, 235)
                            : t < 0.55f ? IM_COL32(250, 200, 80, 225)
                                        : WithAlpha(uiTheme.accent, 215);
        fg->AddTriangleFilled(tip, left, right, fillCol);
        fg->AddTriangle(tip, left, right, IM_COL32(0, 0, 0, 190), 1.2f);
    }
}

void DrawPlayerOverlays(ImDrawList* fg,
                        int winW, int winH,
                        const std::vector<EspPlayerRenderData>& players,
                        double camX, double camZ, float camYaw,
                        const lc::HudLayout& hudLayout,
                        const Theme& uiTheme,
                        const lc::SharedConfig& cfg,
                        const EspProjectFn& project) {
    if (!fg || winW <= 0 || winH <= 0) return;
    if (cfg.playerEsp && project && !players.empty()) {
        DrawPlayerEsp(fg, winW, winH, players, uiTheme, project, cfg.playerEsp3d);
    }
    if (cfg.pointers && !players.empty()) {
        DrawPointers(fg, winW, winH, players, camX, camZ, camYaw, uiTheme);
    }
    if (cfg.radar) {
        DrawRadar(fg, winW, winH, players, camX, camZ, camYaw, hudLayout, uiTheme);
    }
}

void DrawFreecamBodyMarker(ImDrawList* fg,
                           int winW, int winH,
                           double bodyX, double bodyY, double bodyZ,
                           double distanceBlocks,
                           const Theme& uiTheme,
                           const EspProjectFn& project) {
    if (!fg || !project || winW <= 0 || winH <= 0) return;
    EspBoxRect bounds;
    const ImU32 lineCol = WithAlpha(uiTheme.accent, 225);
    const bool drawn = DrawBox3D(
        fg, bodyX, bodyY + 0.9, bodyZ, 0.3, 0.9, 0.3,
        winW, winH, lineCol, 0.12f, 1.8f, 4, project, &bounds);
    float lx = 0.0f, ly = 0.0f;
    bool haveLabel = project(bodyX, bodyY + 2.15, bodyZ, &lx, &ly) &&
        std::isfinite(lx) && std::isfinite(ly);
    if (!haveLabel && drawn && bounds.valid) {
        lx = (bounds.minX + bounds.maxX) * 0.5f;
        ly = bounds.minY - 12.0f;
        haveLabel = true;
    }
    if (!haveLabel) return;
    char label[48];
    snprintf(label, sizeof(label), "BODY %.0fm", distanceBlocks);
    const float fontSize = 10.5f;
    const float tw = TextWidth(label, fontSize);
    const float padX = 5.0f;
    const float padY = 2.0f;
    const ImVec2 pMin(lx - tw * 0.5f - padX, ly - fontSize - padY);
    const ImVec2 pMax(lx + tw * 0.5f + padX, ly + padY);
    fg->AddRectFilled(pMin, pMax, WithAlpha(uiTheme.shadow, 175), 3.0f);
    fg->AddRect(pMin, pMax, WithAlpha(uiTheme.accent, 140), 3.0f, 0, 1.0f);
    TextCentered(fg, lx, pMin.y + padY, label, fontSize, uiTheme.text);
}

namespace {

ImU32 BaseTierColor(lc::BaseTier tier, const Theme& uiTheme) {
    switch (tier) {
        case lc::BaseTier::Mega:   return IM_COL32(255, 92, 108, 255);
        case lc::BaseTier::High:   return IM_COL32(255, 200, 72, 255);
        case lc::BaseTier::Medium: return WithAlpha(uiTheme.accent, 255);
        case lc::BaseTier::Low:
        default:                   return IM_COL32(130, 178, 224, 235);
    }
}

ImU32 BaseKindColor(lc::BaseBlockKind kind) {
    switch (kind) {
        case lc::BaseBlockKind::Beacon:           return IM_COL32(255, 130, 235, 255);
        case lc::BaseBlockKind::ShulkerBox:       return IM_COL32(226, 110, 255, 255);
        case lc::BaseBlockKind::EnderChest:       return IM_COL32(165, 105, 255, 255);
        case lc::BaseBlockKind::EnchantingTable:  return IM_COL32(80, 220, 255, 255);
        case lc::BaseBlockKind::BrewingStand:     return IM_COL32(255, 165, 95, 255);
        case lc::BaseBlockKind::TrappedChest:     return IM_COL32(255, 95, 95, 255);
        case lc::BaseBlockKind::Hopper:           return IM_COL32(160, 185, 210, 240);
        case lc::BaseBlockKind::Bed:              return IM_COL32(255, 120, 145, 245);
        case lc::BaseBlockKind::MinecartChest:    return IM_COL32(255, 210, 90, 255);
        case lc::BaseBlockKind::MinecartHopper:   return IM_COL32(150, 215, 255, 255);
        case lc::BaseBlockKind::ArmorStand:       return IM_COL32(195, 165, 255, 245);
        case lc::BaseBlockKind::ItemFrame:        return IM_COL32(240, 220, 140, 235);
        case lc::BaseBlockKind::Tunnel:           return IM_COL32(95, 235, 185, 225);
        case lc::BaseBlockKind::Machine:          return IM_COL32(255, 148, 77, 245);
        case lc::BaseBlockKind::Redstone:         return IM_COL32(255, 84, 125, 245);
        case lc::BaseBlockKind::Beehive:          return IM_COL32(145, 245, 107, 245);
        case lc::BaseBlockKind::HoneyNest:        return IM_COL32(245, 215, 95, 235);
        case lc::BaseBlockKind::AmethystCluster:
        case lc::BaseBlockKind::AmethystBud:
        case lc::BaseBlockKind::BuddingAmethyst:  return IM_COL32(209, 155, 255, 245);
        case lc::BaseBlockKind::LightAnomaly:     return IM_COL32(242, 245, 125, 245);
        default:                                  return IM_COL32(255, 185, 70, 245);
    }
}

ImU32 BaseCategoryColor(lc::BaseObjectCategory cat) {
    switch (cat) {
        case lc::BaseObjectCategory::Containers:  return IM_COL32(255, 202, 84, 235);
        case lc::BaseObjectCategory::EnderChests: return IM_COL32(183, 138, 255, 235);
        case lc::BaseObjectCategory::Hoppers:     return IM_COL32(81, 229, 255, 235);
        case lc::BaseObjectCategory::Machines:    return IM_COL32(255, 148, 77, 235);
        case lc::BaseObjectCategory::Redstone:    return IM_COL32(255, 84, 125, 235);
        case lc::BaseObjectCategory::Spawners:    return IM_COL32(255, 99, 241, 235);
        case lc::BaseObjectCategory::Displays:    return IM_COL32(112, 166, 255, 235);
        case lc::BaseObjectCategory::Amethyst:    return IM_COL32(209, 155, 255, 235);
        case lc::BaseObjectCategory::Growth:      return IM_COL32(145, 245, 107, 235);
        case lc::BaseObjectCategory::Anomalies:   return IM_COL32(242, 245, 125, 235);
        case lc::BaseObjectCategory::Count:
        default:                                  return IM_COL32(220, 230, 245, 220);
    }
}

void DrawBaseDirectionArrow(ImDrawList* fg, ImVec2 center, float size,
                            double dx, double dz, float camYaw, ImU32 color) {
    if (!fg || !std::isfinite(dx) || !std::isfinite(dz) || !std::isfinite(camYaw)) return;
    const double lenSq = dx * dx + dz * dz;
    if (!std::isfinite(lenSq) || lenSq < 1e-4) return;
    const float radToDeg = 57.2957795f;
    const float degToRad = 0.0174532925f;
    const float targetYaw = (float)(std::atan2(-dx, dz) * radToDeg);
    const float delta = std::remainderf(targetYaw - camYaw, 360.0f);
    if (!std::isfinite(delta)) return;
    const float ang = delta * degToRad;
    const float fx = std::sin(ang);
    const float fy = -std::cos(ang);
    const float px = -fy;
    const float py = fx;
    const ImVec2 tip(center.x + fx * size, center.y + fy * size);
    const ImVec2 left(center.x - fx * size * 0.65f + px * size * 0.62f,
                      center.y - fy * size * 0.65f + py * size * 0.62f);
    const ImVec2 right(center.x - fx * size * 0.65f - px * size * 0.62f,
                       center.y - fy * size * 0.65f - py * size * 0.62f);
    fg->AddTriangleFilled(tip, left, right, color);
}

} // namespace

void DrawBaseFinder(ImDrawList* fg,
                    int winW, int winH,
                    const std::vector<lc::BaseSite>& sites,
                    double camX, double camY, double camZ, float camYaw,
                    const EspBaseFinderOptions& options,
                    const lc::HudLayout& hudLayout,
                    const Theme& uiTheme,
                    const EspProjectFn& project) {
    if (!fg || winW <= 0 || winH <= 0 || sites.empty()) return;
    if (!std::isfinite(camX) || !std::isfinite(camY) || !std::isfinite(camZ) ||
        !std::isfinite(camYaw)) {
        return;
    }

    const float minXGuard = -(float)winW;
    const float maxXGuard = (float)winW * 2.0f;
    const float minYGuard = -(float)winH;
    const float maxYGuard = (float)winH * 2.0f;
    auto sanePt = [&](float x, float y) {
        return std::isfinite(x) && std::isfinite(y) &&
               x >= minXGuard && x <= maxXGuard &&
               y >= minYGuard && y <= maxYGuard;
    };

    const ImVec2 tracerOrigin((float)winW * 0.5f, (float)winH);
    const float baseFont = ImGui::GetFontSize();

    if (project && (options.columns || options.tracers)) {
        for (size_t i = 0; i < sites.size(); ++i) {
            const lc::BaseSite& site = sites[i];
            const double toX = site.centerX - camX;
            const double toZ = site.centerZ - camZ;
            const double horizDist = std::hypot(toX, toZ);
            if (!std::isfinite(horizDist) || horizDist > options.tracerMaxDist) continue;

            const ImU32 tierCol = BaseTierColor(site.tier, uiTheme);

            if (options.columns) {
                // Crisp 1x1-block segmented vertical beacon pillar (Meteor StashFinder style)
                // instead of a giant cluster bounding box spanning empty terrain.
                const double colBottom = (double)site.minY;
                const double desiredTop = (std::max)((double)site.maxY + 48.0, camY + 32.0);
                const double colTop = (std::min)(desiredTop, colBottom + 160.0);
                const ImU32 pillarCol = WithAlpha(tierCol, 175);
                const double corners[4][2] = {
                    { site.centerX - 0.5, site.centerZ - 0.5 },
                    { site.centerX + 0.5, site.centerZ - 0.5 },
                    { site.centerX + 0.5, site.centerZ + 0.5 },
                    { site.centerX - 0.5, site.centerZ + 0.5 },
                };
                const double step = 8.0;
                for (int c = 0; c < 4; ++c) {
                    const double cx = corners[c][0];
                    const double cz = corners[c][1];
                    for (double y0 = colBottom; y0 < colTop; y0 += step) {
                        const double y1 = (std::min)(y0 + step, colTop);
                        float x0 = 0.0f, sy0 = 0.0f, x1 = 0.0f, sy1 = 0.0f;
                        if (!project(cx, y0, cz, &x0, &sy0)) continue;
                        if (!project(cx, y1, cz, &x1, &sy1)) continue;
                        if (!sanePt(x0, sy0) || !sanePt(x1, sy1)) continue;
                        fg->AddLine(ImVec2(x0, sy0), ImVec2(x1, sy1), pillarCol, 1.3f);
                    }
                }

                // Close-range highlights for individual detected containers/workstations.
                if (horizDist <= options.highlightRange) {
                    for (size_t h = 0; h < site.highlights.size(); ++h) {
                        const lc::BaseObservation& obs = site.highlights[h];
                        const ImU32 hCol = BaseKindColor(obs.kind);
                        DrawBox3D(fg, (double)obs.x + 0.5, (double)obs.y + 0.5, (double)obs.z + 0.5,
                                  0.48, 0.48, 0.48, winW, winH, hCol, 0.08f, 1.2f, 4, project);
                    }
                }

                // Floating world summary pill.
                float lx = 0.0f, ly = 0.0f;
                if (project(site.centerX, (double)site.maxY + 2.2, site.centerZ, &lx, &ly) &&
                    sanePt(lx, ly) &&
                    lx >= -80.0f && lx <= (float)winW + 80.0f &&
                    ly >= -40.0f && ly <= (float)winH + 40.0f) {
                    const int by = (int)std::floor(site.centerY);
                    const double dy = site.centerY - camY;
                    const int ady = (int)std::llround(std::fabs(dy));
                    char line1[112];
                    if (ady >= 2) {
                        snprintf(line1, sizeof(line1), "%s · %d · %.0fm · y%d (%dm %s)",
                                 lc::BaseTierLabel(site.tier), site.score, horizDist,
                                 by, ady, dy < 0.0 ? "down" : "up");
                    } else {
                        snprintf(line1, sizeof(line1), "%s · %d · %.0fm · y%d",
                                 lc::BaseTierLabel(site.tier), site.score, horizDist, by);
                    }
                    const std::string line2 = site.counts.summaryTag(3);
                    const float f1 = baseFont * 0.72f;
                    const float f2 = baseFont * 0.62f;
                    const float w1 = TextWidth(line1, f1);
                    const float w2 = line2.empty() ? 0.0f : TextWidth(line2.c_str(), f2);
                    const float padX = 6.0f;
                    const float padY = 3.0f;
                    const float boxW = (std::max)(w1, w2) + padX * 2.0f;
                    const float boxH = padY * 2.0f + f1 + (line2.empty() ? 0.0f : f2 + 2.0f);
                    const ImVec2 pMin(lx - boxW * 0.5f, ly - boxH);
                    const ImVec2 pMax(lx + boxW * 0.5f, ly);
                    fg->AddRectFilled(pMin, pMax, WithAlpha(uiTheme.shadow, 195), 4.0f);
                    fg->AddRect(pMin, pMax, WithAlpha(tierCol, 190), 4.0f, 0, 1.1f);
                    TextCentered(fg, lx, pMin.y + padY, line1, f1, tierCol);
                    if (!line2.empty()) {
                        TextCentered(fg, lx, pMin.y + padY + f1 + 2.0f, line2.c_str(), f2, uiTheme.text);
                    }
                }
            }

            if (options.tracers && horizDist > options.arrivalHideDist) {
                float alphaScale = 1.0f;
                const double fadeEnd = options.arrivalHideDist + 16.0;
                if (horizDist < fadeEnd) {
                    alphaScale = (float)((horizDist - options.arrivalHideDist) / 16.0);
                    if (alphaScale < 0.15f) alphaScale = 0.15f;
                }
                const ImU32 lineCol = ScaleAlpha(WithAlpha(tierCol, 210), alphaScale);
                float tx = 0.0f, ty = 0.0f;
                if (project(site.centerX, site.centerY, site.centerZ, &tx, &ty) &&
                    sanePt(tx, ty)) {
                    fg->AddLine(tracerOrigin, ImVec2(tx, ty), lineCol, 1.35f);
                } else {
                    const float radToDeg = 57.2957795f;
                    const float degToRad = 0.0174532925f;
                    const float targetYaw = (float)(std::atan2(-toX, toZ) * radToDeg);
                    const float delta = std::remainderf(targetYaw - camYaw, 360.0f);
                    if (!std::isfinite(delta)) continue;
                    const float ang = delta * degToRad;
                    const float radius = (float)(std::min)(winW, winH) * 0.34f;
                    const ImVec2 edge((float)winW * 0.5f + std::sin(ang) * radius,
                                      (float)winH * 0.5f - std::cos(ang) * radius);
                    fg->AddLine(tracerOrigin, edge, ScaleAlpha(lineCol, 0.72f), 1.15f);
                }
            }
        }
    }

    if (options.hud) {
        const size_t maxRows = (std::min)(sites.size(), (size_t)6);
        const lc::HudElementLayout bfLayout = hudLayout.Resolve(lc::ELEM_BASEFINDER);
        const float sc = bfLayout.scale;
        const float padX = 11.0f * sc;
        const float padY = 8.0f * sc;
        const float titleSize = baseFont * sc;
        const float rowSize = baseFont * 0.92f * sc;
        const float subSize = baseFont * 0.80f * sc;
        const float rowH = rowSize + subSize + 8.0f * sc;
        const float headerH = titleSize + 7.0f * sc;
        const float arrowZone = 16.0f * sc;

        static thread_local std::vector<std::string> mainLines;
        static thread_local std::vector<std::string> subLines;
        static thread_local std::vector<ImU32> rowCols;
        mainLines.clear();
        subLines.clear();
        rowCols.clear();
        mainLines.reserve(maxRows);
        subLines.reserve(maxRows);
        rowCols.reserve(maxRows);

        float maxTextW = TextWidth("Base Finder", titleSize) + 28.0f * sc;
        for (size_t i = 0; i < maxRows; ++i) {
            const lc::BaseSite& site = sites[i];
            const double horizDist = std::hypot(site.centerX - camX, site.centerZ - camZ);
            const int bx = (int)std::floor(site.centerX);
            const int by = (int)std::floor(site.centerY);
            const int bz = (int)std::floor(site.centerZ);
            const double dy = site.centerY - camY;
            const int ady = (int)std::llround(std::fabs(dy));
            char mainBuf[128];
            if (ady >= 2) {
                snprintf(mainBuf, sizeof(mainBuf), "%s %d, %d, %d  %.0fm (%dm %s)",
                         lc::BaseTierLabel(site.tier), bx, by, bz,
                         horizDist, ady, dy < 0.0 ? "down" : "up");
            } else {
                snprintf(mainBuf, sizeof(mainBuf), "%s %d, %d, %d  %.0fm",
                         lc::BaseTierLabel(site.tier), bx, by, bz, horizDist);
            }
            char subBuf[128];
            const std::string tag = site.counts.summaryTag(3);
            snprintf(subBuf, sizeof(subBuf), "score %d · %s",
                     site.score, tag.empty() ? "storage" : tag.c_str());
            maxTextW = (std::max)(maxTextW, TextWidth(mainBuf, rowSize));
            maxTextW = (std::max)(maxTextW, TextWidth(subBuf, subSize));
            mainLines.push_back(mainBuf);
            subLines.push_back(subBuf);
            rowCols.push_back(BaseTierColor(site.tier, uiTheme));
        }

        const float contentW = padX * 2.0f + arrowZone + maxTextW;
        const float contentH = padY * 2.0f + headerH + rowH * (float)maxRows;
        const ImVec2 tl = lc::HudElementPixelPos(bfLayout, contentW, contentH, winW, winH);
        const ImVec2 pMax(tl.x + contentW, tl.y + contentH);

        Panel(fg, uiTheme, tl, pMax, sc);
        float curY = tl.y + padY;
        Text(fg, ImVec2(tl.x + padX, curY), "Base Finder", titleSize, uiTheme.text);
        char countBuf[16];
        snprintf(countBuf, sizeof(countBuf), "%d", (int)sites.size());
        TextRight(fg, ImVec2(pMax.x - padX, curY), countBuf, titleSize, uiTheme.accent);
        curY += headerH;

        for (size_t i = 0; i < maxRows; ++i) {
            const lc::BaseSite& site = sites[i];
            const ImVec2 arrowCenter(tl.x + padX + 5.5f * sc, curY + (rowH - 4.0f * sc) * 0.5f);
            DrawBaseDirectionArrow(fg, arrowCenter, 5.0f * sc,
                                   site.centerX - camX, site.centerZ - camZ, camYaw, rowCols[i]);
            const float textX = tl.x + padX + arrowZone;
            TextShadowed(fg, ImVec2(textX, curY), mainLines[i].c_str(), rowSize,
                         rowCols[i], WithAlpha(uiTheme.shadow, 155), 1.0f);
            TextShadowed(fg, ImVec2(textX, curY + rowSize + 1.0f * sc), subLines[i].c_str(), subSize,
                         uiTheme.textDim, WithAlpha(uiTheme.shadow, 105), 1.0f);
            curY += rowH;
        }
    }
}

void DrawBaseFinderLiveAndInspect(ImDrawList* fg,
                                  int winW, int winH,
                                  const std::vector<lc::BaseLiveMarker>& markers,
                                  bool detailLimited,
                                  double camX, double camY, double camZ,
                                  float camYaw, float camPitch,
                                  bool showInspectCard,
                                  const Theme& uiTheme,
                                  const EspProjectFn& project) {
    if (!fg || !project || winW <= 0 || winH <= 0 || markers.empty()) return;
    if (!std::isfinite(camX) || !std::isfinite(camY) || !std::isfinite(camZ) ||
        !std::isfinite(camYaw) || !std::isfinite(camPitch)) {
        return;
    }

    const float minXGuard = -(float)winW;
    const float maxXGuard = (float)winW * 2.0f;
    const float minYGuard = -(float)winH;
    const float maxYGuard = (float)winH * 2.0f;
    auto sanePt = [&](float x, float y) {
        return std::isfinite(x) && std::isfinite(y) &&
               x >= minXGuard && x <= maxXGuard &&
               y >= minYGuard && y <= maxYGuard;
    };

    // Draw close-range live markers colored by category (up to 2,048 sorted closest-first).
    const size_t drawLimit = (std::min)(markers.size(), (size_t)2048);
    for (size_t i = 0; i < drawLimit; ++i) {
        const lc::BaseLiveMarker& m = markers[i];
        const double cx = (m.minX + m.maxX) * 0.5;
        const double cy = (m.minY + m.maxY) * 0.5;
        const double cz = (m.minZ + m.maxZ) * 0.5;
        const double hx = (std::max)(0.45, (m.maxX - m.minX) * 0.5 - 0.02);
        const double hy = (std::max)(0.45, (m.maxY - m.minY) * 0.5 - 0.02);
        const double hz = (std::max)(0.45, (m.maxZ - m.minZ) * 0.5 - 0.02);
        // Fast center-point frustum cull for 1x1x1 markers; let multi-block formations
        // and tall plant columns pass straight to DrawBox3D (which checks all 8 corners).
        if (hx <= 0.55 && hy <= 0.55 && hz <= 0.55) {
            float sx = 0.0f, sy = 0.0f;
            if (!project(cx, cy, cz, &sx, &sy) || !sanePt(sx, sy)) continue;
        }
        const ImU32 col = BaseCategoryColor(m.category);
        DrawBox3D(fg, cx, cy, cz, hx, hy, hz, winW, winH, col, 0.05f, 1.0f, 3, project);
    }

    if (!showInspectCard) return;

    // Standard Minecraft yaw/pitch to unit forward vector (yaw=0 -> +Z, yaw=90 -> -X).
    const double degToRad = 0.017453292519943295;
    const double yawRad = (double)camYaw * degToRad;
    const double pitchRad = (double)camPitch * degToRad;
    const double cp = std::cos(pitchRad);
    const double fwdX = -std::sin(yawRad) * cp;
    const double fwdY = -std::sin(pitchRad);
    const double fwdZ = std::cos(yawRad) * cp;

    const lc::BaseInspectFocus focus =
        lc::FindCrosshairFocus(markers, camX, camY, camZ, fwdX, fwdY, fwdZ, 128.0);
    if (!focus.valid) return;

    const lc::BaseLiveMarker& target = markers[focus.targetIndex];
    const double tcx = (target.minX + target.maxX) * 0.5;
    const double tcy = (target.minY + target.maxY) * 0.5;
    const double tcz = (target.minZ + target.maxZ) * 0.5;

    float ax = 0.0f, ay = 0.0f;
    if (!project(tcx, target.maxY + 0.35, tcz, &ax, &ay) || !sanePt(ax, ay)) {
        if (!project(tcx, tcy, tcz, &ax, &ay) || !sanePt(ax, ay)) return;
    }

    // Group nearby markers by label and category.
    std::map<std::string, std::pair<int, lc::BaseObjectCategory> > groups;
    int catCounts[(size_t)lc::BaseObjectCategory::Count] = {0};
    for (size_t i = 0; i < focus.nearbyIndices.size(); ++i) {
        const lc::BaseLiveMarker& nm = markers[focus.nearbyIndices[i]];
        const int cIdx = (int)nm.category;
        if (cIdx >= 0 && cIdx < (int)lc::BaseObjectCategory::Count) {
            catCounts[cIdx] += (std::max)(1, nm.count);
        }
        std::string key = nm.label[0] ? nm.label : lc::BaseKindDisplayLabel(nm.kind);
        std::map<std::string, std::pair<int, lc::BaseObjectCategory> >::iterator it = groups.find(key);
        if (it == groups.end()) groups[key] = std::make_pair((std::max)(1, nm.count), nm.category);
        else it->second.first += (std::max)(1, nm.count);
    }

    struct GroupRow {
        std::string label;
        int count;
        lc::BaseObjectCategory cat;
    };
    std::vector<GroupRow> rows;
    rows.reserve(groups.size());
    for (std::map<std::string, std::pair<int, lc::BaseObjectCategory> >::const_iterator it = groups.begin();
         it != groups.end(); ++it) {
        GroupRow r;
        r.label = it->first;
        r.count = it->second.first;
        r.cat = it->second.second;
        rows.push_back(r);
    }
    std::sort(rows.begin(), rows.end(), [](const GroupRow& a, const GroupRow& b) {
        if (a.count != b.count) return a.count > b.count;
        return a.label < b.label;
    });
    const size_t shownRows = (std::min)(rows.size(), (size_t)8);
    int legendItems = 0;
    for (int c = 0; c < (int)lc::BaseObjectCategory::Count; ++c) {
        if (catCounts[c] > 0) ++legendItems;
    }

    const float baseFont = ImGui::GetFontSize();
    const float headSize = baseFont;
    const float bodySize = baseFont * 0.82f;
    const float footSize = baseFont * 0.75f;
    const float padX = 11.0f;
    const float padY = 9.0f;
    const float cardW = (std::max)(248.0f, baseFont * 15.5f);

    char coordBuf[80];
    snprintf(coordBuf, sizeof(coordBuf), "%d, %d, %d",
             (int)std::floor(tcx), (int)std::floor(tcy), (int)std::floor(tcz));
    const bool hasDetail = (target.detail[0] != '\0');
    const float detailW = cardW - 2.0f * padX;
    const float detailH = hasDetail
        ? ImGui::GetFont()->CalcTextSizeA(bodySize, 10000.0f, detailW, target.detail).y + 3.0f
        : 0.0f;
    const float rowH = bodySize + 4.0f;
    const int legendRows = (legendItems + 1) / 2;
    const float cardH = padY * 2.0f +
                        (headSize + 2.0f) +
                        (bodySize + 4.0f) +
                        detailH +
                        4.0f +
                        (float)shownRows * rowH +
                        (rows.size() > shownRows ? rowH : 0.0f) +
                        (legendRows > 0 ? (4.0f + (float)legendRows * (bodySize + 2.0f)) : 0.0f) +
                        (footSize + 6.0f);

    float px = ax + 22.0f;
    float py = ay - cardH * 0.35f;
    if (px + cardW > (float)winW - 8.0f) px = ax - 22.0f - cardW;
    if (px < 8.0f) px = (std::max)(8.0f, ax - cardW * 0.5f);
    if (py < 32.0f) py = 32.0f;
    if (py + cardH > (float)winH - 8.0f) py = (std::max)(8.0f, (float)winH - cardH - 8.0f);

    const ImVec2 tl(px, py);
    const ImVec2 br(px + cardW, py + cardH);
    const ImU32 targetCol = BaseCategoryColor(target.category);

    // Thin connector line + anchor dot.
    const float edgeX = (std::max)(tl.x, (std::min)(ax, br.x));
    const float edgeY = (std::max)(tl.y, (std::min)(ay, br.y));
    fg->AddLine(ImVec2(ax, ay), ImVec2(edgeX, edgeY), WithAlpha(uiTheme.accent, 210), 1.15f);
    fg->AddCircleFilled(ImVec2(ax, ay), 2.5f, WithAlpha(targetCol, 240));

    Panel(fg, uiTheme, tl, br, 1.0f);
    float cy = tl.y + padY;
    char distBuf[24];
    snprintf(distBuf, sizeof(distBuf), "%.0fm", focus.distance);
    TextRight(fg, ImVec2(br.x - padX, cy), distBuf, headSize, uiTheme.text);
    fg->PushClipRect(ImVec2(tl.x, cy),
                     ImVec2(br.x - padX - TextWidth(distBuf, headSize) - 8.0f, cy + headSize + 2.0f), true);
    Text(fg, ImVec2(tl.x + padX, cy),
         target.label[0] ? target.label : lc::BaseKindDisplayLabel(target.kind), headSize, targetCol);
    fg->PopClipRect();
    cy += headSize + 2.0f;
    Text(fg, ImVec2(tl.x + padX, cy), coordBuf, bodySize, uiTheme.textDim);
    cy += bodySize + 4.0f;
    if (hasDetail) {
        fg->AddText(ImGui::GetFont(), bodySize, ImVec2(tl.x + padX, cy),
                    uiTheme.text, target.detail, nullptr, detailW);
        cy += detailH;
    }
    fg->AddLine(ImVec2(tl.x + padX, cy), ImVec2(br.x - padX, cy),
                WithAlpha(uiTheme.textFaint, 70), 1.0f);
    cy += 4.0f;

    for (size_t i = 0; i < shownRows; ++i) {
        const ImU32 rCol = BaseCategoryColor(rows[i].cat);
        fg->AddRectFilled(ImVec2(tl.x + padX, cy + 3.0f),
                          ImVec2(tl.x + padX + 4.0f, cy + bodySize - 1.0f),
                          rCol, 1.0f);
        TextShadowed(fg, ImVec2(tl.x + padX + 8.0f, cy), rows[i].label.c_str(),
                     bodySize, uiTheme.text, WithAlpha(uiTheme.shadow, 130), 1.0f);
        char cntBuf[16];
        snprintf(cntBuf, sizeof(cntBuf), "%d", rows[i].count);
        TextRight(fg, ImVec2(br.x - padX, cy), cntBuf, bodySize, rCol);
        cy += rowH;
    }
    if (rows.size() > shownRows) {
        char moreBuf[32];
        snprintf(moreBuf, sizeof(moreBuf), "+%d more types", (int)(rows.size() - shownRows));
        TextShadowed(fg, ImVec2(tl.x + padX, cy), moreBuf, bodySize, uiTheme.textFaint,
                     WithAlpha(uiTheme.shadow, 120), 1.0f);
        cy += rowH;
    }

    if (legendRows > 0) {
        cy += 4.0f;
        fg->PushClipRect(ImVec2(tl.x + padX, cy), ImVec2(br.x - padX, br.y - 2.0f), true);
        int n = 0;
        for (int c = 0; c < (int)lc::BaseObjectCategory::Count; ++c) {
            if (catCounts[c] <= 0) continue;
            const float lx = tl.x + padX + (n % 2 == 1 ? (cardW - padX * 2.0f) * 0.5f : 0.0f);
            const float ly = cy + (float)(n / 2) * (bodySize + 2.0f);
            const ImU32 lCol = BaseCategoryColor((lc::BaseObjectCategory)c);
            fg->AddRectFilled(ImVec2(lx, ly + 3.0f), ImVec2(lx + 4.0f, ly + bodySize - 2.0f), lCol, 1.0f);
            char legBuf[48];
            snprintf(legBuf, sizeof(legBuf), "%d %s", catCounts[c],
                     lc::BaseObjectCategoryLabel((lc::BaseObjectCategory)c));
            TextShadowed(fg, ImVec2(lx + 7.0f, ly), legBuf, bodySize * 0.92f,
                         uiTheme.textFaint, WithAlpha(uiTheme.shadow, 120), 1.0f);
            ++n;
        }
        fg->PopClipRect();
        cy += (float)legendRows * (bodySize + 2.0f);
    }

    const char* footer = detailLimited
        ? "Detail limit reached - move closer"
        : "Loaded objects / not proof of a base";
    TextShadowed(fg, ImVec2(tl.x + padX, cy + 4.0f), footer, footSize, uiTheme.textFaint,
                 WithAlpha(uiTheme.shadow, 120), 1.0f);
}

} // namespace ui
} // namespace aoko

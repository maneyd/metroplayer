#include "ui/metro_draw.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

#include "ui/metro_theme.hpp"

namespace resona::ui::metro {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;

void fillGradRect(SDL_Renderer* r, SDL_Rect rect, SDL_Color tl, SDL_Color br) {
    if (rect.w <= 0 || rect.h <= 0) return;
    SDL_Color mid{
        static_cast<uint8_t>((tl.r + br.r) / 2),
        static_cast<uint8_t>((tl.g + br.g) / 2),
        static_cast<uint8_t>((tl.b + br.b) / 2),
        static_cast<uint8_t>((tl.a + br.a) / 2),
    };
    const float x0 = static_cast<float>(rect.x);
    const float y0 = static_cast<float>(rect.y);
    const float x1 = static_cast<float>(rect.x + rect.w);
    const float y1 = static_cast<float>(rect.y + rect.h);
    SDL_Vertex v[4] = {
        {SDL_FPoint{x0, y0}, tl, SDL_FPoint{0, 0}},
        {SDL_FPoint{x1, y0}, mid, SDL_FPoint{0, 0}},
        {SDL_FPoint{x1, y1}, br, SDL_FPoint{0, 0}},
        {SDL_FPoint{x0, y1}, mid, SDL_FPoint{0, 0}},
    };
    int idx[6] = {0, 1, 2, 0, 2, 3};
    SDL_RenderGeometry(r, nullptr, v, 4, idx, 6);
}

}  // namespace

void fillRect(SDL_Renderer* r, SDL_Rect rect, SDL_Color color) {
    if (rect.w <= 0 || rect.h <= 0 || color.a == 0) return;
    SDL_SetRenderDrawColor(r, color.r, color.g, color.b, color.a);
    SDL_RenderFillRect(r, &rect);
}

void fillGradVertical(SDL_Renderer* r, SDL_Rect rect, SDL_Color top, SDL_Color bottom) {
    if (rect.w <= 0 || rect.h <= 0) return;
    if (top.a == 0 && bottom.a == 0) return;
    const float x0 = static_cast<float>(rect.x);
    const float y0 = static_cast<float>(rect.y);
    const float x1 = static_cast<float>(rect.x + rect.w);
    const float y1 = static_cast<float>(rect.y + rect.h);
    SDL_Vertex v[4] = {
        {SDL_FPoint{x0, y0}, top, SDL_FPoint{0, 0}},
        {SDL_FPoint{x1, y0}, top, SDL_FPoint{0, 0}},
        {SDL_FPoint{x1, y1}, bottom, SDL_FPoint{0, 0}},
        {SDL_FPoint{x0, y1}, bottom, SDL_FPoint{0, 0}},
    };
    int idx[6] = {0, 1, 2, 0, 2, 3};
    SDL_RenderGeometry(r, nullptr, v, 4, idx, 6);
}

void drawRectOutline(SDL_Renderer* r, SDL_Rect rect, int thickness, SDL_Color color) {
    if (rect.w <= 0 || rect.h <= 0 || thickness <= 0 || color.a == 0) return;
    fillRect(r, {rect.x, rect.y, rect.w, thickness}, color);
    fillRect(r, {rect.x, rect.y + rect.h - thickness, rect.w, thickness}, color);
    fillRect(r, {rect.x, rect.y, thickness, rect.h}, color);
    fillRect(r, {rect.x + rect.w - thickness, rect.y, thickness, rect.h}, color);
}

void drawLineThick(SDL_Renderer* r, float x0, float y0, float x1, float y1, float thickness, SDL_Color color) {
    const float dx = x1 - x0;
    const float dy = y1 - y0;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len < 0.001f) return;
    const float nx = (-dy / len) * (thickness * 0.5f);
    const float ny = (dx / len) * (thickness * 0.5f);
    SDL_Vertex verts[4] = {
        {SDL_FPoint{x0 + nx, y0 + ny}, color, SDL_FPoint{0, 0}},
        {SDL_FPoint{x1 + nx, y1 + ny}, color, SDL_FPoint{0, 0}},
        {SDL_FPoint{x1 - nx, y1 - ny}, color, SDL_FPoint{0, 0}},
        {SDL_FPoint{x0 - nx, y0 - ny}, color, SDL_FPoint{0, 0}},
    };
    int idx[6] = {0, 1, 2, 0, 2, 3};
    SDL_RenderGeometry(r, nullptr, verts, 4, idx, 6);
}

void fillCircleAA(SDL_Renderer* r, float cx, float cy, float radius, SDL_Color color) {
    if (radius <= 0.0f || color.a == 0) return;
    constexpr int kSegments = 64;
    constexpr float kFeather = 0.65f;
    const float rIn = std::max(0.0f, radius - kFeather);
    const float rOut = radius + kFeather;
    const SDL_Color edgeZero = withAlpha(color, 0);

    std::vector<SDL_Vertex> verts;
    verts.reserve(1 + (kSegments + 1) * 2);
    verts.push_back({SDL_FPoint{cx, cy}, color, SDL_FPoint{0, 0}});
    for (int i = 0; i <= kSegments; ++i) {
        const float a = i * kTwoPi / kSegments;
        const float ca = std::cos(a);
        const float sa = std::sin(a);
        verts.push_back({SDL_FPoint{cx + rIn * ca, cy + rIn * sa}, color, SDL_FPoint{0, 0}});
    }
    for (int i = 0; i <= kSegments; ++i) {
        const float a = i * kTwoPi / kSegments;
        const float ca = std::cos(a);
        const float sa = std::sin(a);
        verts.push_back({SDL_FPoint{cx + rOut * ca, cy + rOut * sa}, edgeZero, SDL_FPoint{0, 0}});
    }

    std::vector<int> idx;
    idx.reserve(kSegments * 9);
    const int outBase = 1 + (kSegments + 1);
    for (int i = 0; i < kSegments; ++i) {
        const int in0 = 1 + i;
        const int in1 = 1 + i + 1;
        const int out0 = outBase + i;
        const int out1 = outBase + i + 1;
        if (rIn > 0.01f) {
            idx.push_back(0);
            idx.push_back(in0);
            idx.push_back(in1);
        }
        idx.push_back(in0);
        idx.push_back(out0);
        idx.push_back(in1);
        idx.push_back(in1);
        idx.push_back(out0);
        idx.push_back(out1);
    }
    SDL_RenderGeometry(r, nullptr, verts.data(), static_cast<int>(verts.size()), idx.data(), static_cast<int>(idx.size()));
}

void drawRingAA(SDL_Renderer* r, float cx, float cy, float rInner, float rOuter, SDL_Color color) {
    drawArcRingAA(r, cx, cy, rInner, rOuter, 0.0f, kTwoPi, color);
}

void drawArcRingAA(SDL_Renderer* r, float cx, float cy, float rInner, float rOuter,
                   float startRad, float endRad, SDL_Color color) {
    if (rOuter <= rInner || color.a == 0) return;
    const float span = std::abs(endRad - startRad);
    if (span < 0.001f) return;
    const int steps = std::max(16, static_cast<int>(std::ceil(64.0f * span / kTwoPi)));
    constexpr float kFeather = 0.6f;
    const float r0 = std::max(0.0f, rInner - kFeather);
    float r1 = rInner + kFeather * 0.55f;
    float r2 = rOuter - kFeather * 0.55f;
    const float r3 = rOuter + kFeather;
    if (r1 > r2) {
        const float mid = 0.5f * (rInner + rOuter);
        r1 = mid;
        r2 = mid;
    }
    const SDL_Color edgeZero = withAlpha(color, 0);

    std::vector<SDL_Vertex> verts;
    verts.reserve((steps + 1) * 4);
    std::vector<int> idx;
    idx.reserve(steps * 18);
    for (int i = 0; i <= steps; ++i) {
        const float t = static_cast<float>(i) / steps;
        const float a = startRad + t * (endRad - startRad);
        const float ca = std::cos(a);
        const float sa = std::sin(a);
        verts.push_back({SDL_FPoint{cx + r0 * ca, cy + r0 * sa}, edgeZero, SDL_FPoint{0, 0}});
        verts.push_back({SDL_FPoint{cx + r1 * ca, cy + r1 * sa}, color, SDL_FPoint{0, 0}});
        verts.push_back({SDL_FPoint{cx + r2 * ca, cy + r2 * sa}, color, SDL_FPoint{0, 0}});
        verts.push_back({SDL_FPoint{cx + r3 * ca, cy + r3 * sa}, edgeZero, SDL_FPoint{0, 0}});
    }
    for (int i = 0; i < steps; ++i) {
        const int b0 = i * 4;
        const int b1 = (i + 1) * 4;
        for (int band = 0; band < 3; ++band) {
            if (band == 1 && r2 <= r1 + 0.01f) continue;
            const int v0 = b0 + band;
            const int v1 = b0 + band + 1;
            const int v2 = b1 + band;
            const int v3 = b1 + band + 1;
            idx.push_back(v0);
            idx.push_back(v1);
            idx.push_back(v2);
            idx.push_back(v2);
            idx.push_back(v1);
            idx.push_back(v3);
        }
    }
    SDL_RenderGeometry(r, nullptr, verts.data(), static_cast<int>(verts.size()), idx.data(), static_cast<int>(idx.size()));
}

void drawCircleButton(SDL_Renderer* r, SDL_Rect rect, bool pressed, bool filledWhite) {
    const float cx = rect.x + rect.w * 0.5f;
    const float cy = rect.y + rect.h * 0.5f;
    const float radius = std::min(rect.w, rect.h) * 0.5f * (pressed ? 0.92f : 1.0f);
    if (pressed || filledWhite) {
        fillCircleAA(r, cx, cy, radius, kWhite);
    } else {
        drawRingAA(r, cx, cy, radius - 2.0f, radius, kWhite);
    }
}

void drawBackArrow(SDL_Renderer* r, SDL_Rect box, SDL_Color color) {
    const float cx = box.x + box.w * 0.5f;
    const float cy = box.y + box.h * 0.5f;
    const float s = std::min(box.w, box.h) * 0.36f;
    drawLineThick(r, cx - s, cy, cx + s, cy, 2.2f, color);
    drawLineThick(r, cx - s, cy, cx, cy - s, 2.2f, color);
    drawLineThick(r, cx - s, cy, cx, cy + s, 2.2f, color);
}

void drawRefreshIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color) {
    const float cx = box.x + box.w * 0.5f;
    const float cy = box.y + box.h * 0.5f;
    const float rad = std::min(box.w, box.h) * 0.26f;
    drawArcRingAA(r, cx, cy, rad - 1.9f, rad, -kPi * 0.20f, kPi * 1.45f, color);
    const float tipA = -kPi * 0.20f;
    const float rMid = rad - 0.95f;
    const float ux = std::cos(tipA);
    const float uy = std::sin(tipA);
    // Arrowhead triangle pointing forward CCW along tangent (-uy, ux)
    const float tipX = cx + rMid * ux + uy * 3.8f;
    const float tipY = cy + rMid * uy - ux * 3.8f;
    const float baseX = cx + rMid * ux - uy * 0.5f;
    const float baseY = cy + rMid * uy + ux * 0.5f;
    SDL_Vertex arrow[3] = {
        {SDL_FPoint{tipX, tipY}, color, SDL_FPoint{0, 0}},
        {SDL_FPoint{baseX + ux * 3.4f, baseY + uy * 3.4f}, color, SDL_FPoint{0, 0}},
        {SDL_FPoint{baseX - ux * 3.4f, baseY - uy * 3.4f}, color, SDL_FPoint{0, 0}},
    };
    SDL_RenderGeometry(r, nullptr, arrow, 3, nullptr, 0);
}

void drawSearchIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color, float stroke) {
    const float cx = box.x + box.w * 0.42f;
    const float cy = box.y + box.h * 0.42f;
    const float rad = std::min(box.w, box.h) * 0.28f;
    drawRingAA(r, cx, cy, rad - stroke, rad, color);
    const float start = rad * 0.68f;
    const float end = std::min(box.w, box.h) * 0.42f;
    drawLineThick(r, cx + start, cy + start, cx + end, cy + end, stroke, color);
}

void drawClockIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color) {
    const float cx = box.x + box.w * 0.5f;
    const float cy = box.y + box.h * 0.5f;
    const float rad = std::min(box.w, box.h) * 0.42f;
    drawRingAA(r, cx, cy, rad - 1.8f, rad, color);
    drawLineThick(r, cx, cy, cx, cy - rad * 0.55f, 1.8f, color);
    drawLineThick(r, cx, cy, cx + rad * 0.4f, cy + rad * 0.25f, 1.8f, color);
}

void drawMusicNoteIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color) {
    const float x = static_cast<float>(box.x);
    const float y = static_cast<float>(box.y);
    const float w = static_cast<float>(box.w);
    const float h = static_cast<float>(box.h);
    const float stemW = std::max(1.8f, w * 0.08f);
    const float beamH = std::max(2.4f, h * 0.12f);
    const float rHead = std::max(2.0f, w * 0.135f);

    const float s1x = x + w * 0.36f;
    const float s2x = x + w * 0.78f;
    const float b1y = y + h * 0.24f;
    const float b2y = y + h * 0.14f;
    const float h1y = y + h * 0.76f;
    const float h2y = y + h * 0.66f;

    // Non-overlapping beam quad + stems anchored to notehead centers
    SDL_Vertex beam[4] = {
        {SDL_FPoint{s1x - stemW * 0.5f, b1y}, color, SDL_FPoint{0, 0}},
        {SDL_FPoint{s2x + stemW * 0.5f, b2y}, color, SDL_FPoint{0, 0}},
        {SDL_FPoint{s2x + stemW * 0.5f, b2y + beamH}, color, SDL_FPoint{0, 0}},
        {SDL_FPoint{s1x - stemW * 0.5f, b1y + beamH}, color, SDL_FPoint{0, 0}},
    };
    int bIdx[6] = {0, 1, 2, 0, 2, 3};
    SDL_RenderGeometry(r, nullptr, beam, 4, bIdx, 6);

    SDL_Vertex s1[4] = {
        {SDL_FPoint{s1x - stemW * 0.5f, b1y + beamH}, color, {}},
        {SDL_FPoint{s1x + stemW * 0.5f, b1y + beamH}, color, {}},
        {SDL_FPoint{s1x + stemW * 0.5f, h1y}, color, {}},
        {SDL_FPoint{s1x - stemW * 0.5f, h1y}, color, {}},
    };
    SDL_Vertex s2[4] = {
        {SDL_FPoint{s2x - stemW * 0.5f, b2y + beamH}, color, {}},
        {SDL_FPoint{s2x + stemW * 0.5f, b2y + beamH}, color, {}},
        {SDL_FPoint{s2x + stemW * 0.5f, h2y}, color, {}},
        {SDL_FPoint{s2x - stemW * 0.5f, h2y}, color, {}},
    };
    SDL_RenderGeometry(r, nullptr, s1, 4, bIdx, 6);
    SDL_RenderGeometry(r, nullptr, s2, 4, bIdx, 6);

    fillCircleAA(r, s1x - rHead + stemW * 0.5f, h1y, rHead, color);
    fillCircleAA(r, s2x - rHead + stemW * 0.5f, h2y, rHead, color);
}

void drawShuffleIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color) {
    const float x0 = box.x + box.w * 0.15f;
    const float x1 = box.x + box.w * 0.85f;
    const float yTop = box.y + box.h * 0.28f;
    const float yBot = box.y + box.h * 0.72f;
    drawLineThick(r, x0, yBot, x1, yTop, 2.0f, color);
    drawLineThick(r, x0, yTop, x0 + box.w * 0.22f, yTop + box.h * 0.15f, 2.0f, color);
    drawLineThick(r, x0 + box.w * 0.48f, yBot - box.h * 0.15f, x1, yBot, 2.0f, color);
    // Arrowheads on right
    drawLineThick(r, x1 - 4.5f, yTop, x1, yTop, 2.0f, color);
    drawLineThick(r, x1, yTop, x1, yTop + 4.5f, 2.0f, color);
    drawLineThick(r, x1 - 4.5f, yBot, x1, yBot, 2.0f, color);
    drawLineThick(r, x1, yBot, x1, yBot - 4.5f, 2.0f, color);
}

void drawRepeatIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color, bool repeatOne) {
    const float x0 = box.x + box.w * 0.16f;
    const float x1 = box.x + box.w * 0.84f;
    const float yTop = box.y + box.h * 0.28f;
    const float yBot = box.y + box.h * 0.72f;
    drawLineThick(r, x0, yTop, x1, yTop, 2.0f, color);
    drawLineThick(r, x0, yTop, x0, box.y + box.h * 0.48f, 2.0f, color);
    drawLineThick(r, x0, yBot, x1, yBot, 2.0f, color);
    drawLineThick(r, x1, yBot, x1, box.y + box.h * 0.52f, 2.0f, color);
    // Top-right arrow
    drawLineThick(r, x1 - 3.5f, yTop - 3.5f, x1 + 1.0f, yTop, 2.0f, color);
    drawLineThick(r, x1 - 3.5f, yTop + 3.5f, x1 + 1.0f, yTop, 2.0f, color);
    // Bottom-left arrow
    drawLineThick(r, x0 + 3.5f, yBot - 3.5f, x0 - 1.0f, yBot, 2.0f, color);
    drawLineThick(r, x0 + 3.5f, yBot + 3.5f, x0 - 1.0f, yBot, 2.0f, color);
    if (repeatOne) {
        const float cx = box.x + box.w * 0.5f;
        const float cy = box.y + box.h * 0.5f;
        drawLineThick(r, cx, cy - 3.5f, cx, cy + 3.5f, 2.0f, color);
    }
}

void drawHeartIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color, bool filled) {
    if (color.a == 0 || box.w <= 0 || box.h <= 0) return;
    constexpr int kSteps = 64;
    const float cx = box.x + box.w * 0.5f;
    const float s = std::min(box.w, box.h) * 0.80f / 32.0f;
    const float cyOrigin = box.y + box.h * 0.5f - 2.2f * s;
    const float hubX = cx;
    const float hubY = cyOrigin + 1.5f * s;

    SDL_FPoint pts[kSteps];
    for (int i = 0; i < kSteps; ++i) {
        const float t = static_cast<float>(i) * kTwoPi / static_cast<float>(kSteps);
        const float st = std::sin(t);
        const float hx = 16.0f * st * st * st;
        const float hy = -(13.0f * std::cos(t) - 5.0f * std::cos(2.0f * t) -
                           2.0f * std::cos(3.0f * t) - std::cos(4.0f * t));
        pts[i] = {cx + hx * s, cyOrigin + hy * s};
    }

    const SDL_Color edgeZero = withAlpha(color, 0);
    if (filled) {
        constexpr float kFeather = 0.65f;
        std::vector<SDL_Vertex> verts;
        verts.reserve(1 + (kSteps + 1) * 2);
        verts.push_back({SDL_FPoint{hubX, hubY}, color, SDL_FPoint{0, 0}});
        for (int i = 0; i <= kSteps; ++i) {
            const SDL_FPoint& p = pts[i % kSteps];
            verts.push_back({p, color, SDL_FPoint{0, 0}});
        }
        for (int i = 0; i <= kSteps; ++i) {
            const SDL_FPoint& p = pts[i % kSteps];
            const float dx = p.x - hubX;
            const float dy = p.y - hubY;
            const float len = std::max(0.001f, std::sqrt(dx * dx + dy * dy));
            verts.push_back({SDL_FPoint{p.x + (dx / len) * kFeather, p.y + (dy / len) * kFeather},
                             edgeZero, SDL_FPoint{0, 0}});
        }
        std::vector<int> idx;
        idx.reserve(kSteps * 9);
        const int outBase = 1 + (kSteps + 1);
        for (int i = 0; i < kSteps; ++i) {
            const int in0 = 1 + i;
            const int in1 = 1 + i + 1;
            const int out0 = outBase + i;
            const int out1 = outBase + i + 1;
            idx.push_back(0);
            idx.push_back(in0);
            idx.push_back(in1);
            idx.push_back(in0);
            idx.push_back(out0);
            idx.push_back(in1);
            idx.push_back(in1);
            idx.push_back(out0);
            idx.push_back(out1);
        }
        SDL_RenderGeometry(r, nullptr, verts.data(), static_cast<int>(verts.size()), idx.data(), static_cast<int>(idx.size()));
    } else {
        const float half = std::max(0.85f, std::min(box.w, box.h) * 0.035f);
        constexpr float kFeather = 0.55f;
        const float off0 = -half - kFeather;
        const float off1 = -half + kFeather * 0.5f;
        const float off2 = half - kFeather * 0.5f;
        const float off3 = half + kFeather;

        std::vector<SDL_Vertex> verts;
        verts.reserve((kSteps + 1) * 4);
        for (int i = 0; i <= kSteps; ++i) {
            const int idxCur = i % kSteps;
            const SDL_FPoint& prev = pts[(idxCur - 1 + kSteps) % kSteps];
            const SDL_FPoint& cur = pts[idxCur];
            const SDL_FPoint& next = pts[(idxCur + 1) % kSteps];
            const float tx = next.x - prev.x;
            const float ty = next.y - prev.y;
            float nx = ty;
            float ny = -tx;
            const float len = std::max(0.001f, std::sqrt(nx * nx + ny * ny));
            nx /= len;
            ny /= len;
            if (nx * (cur.x - hubX) + ny * (cur.y - hubY) < 0.0f) {
                nx = -nx;
                ny = -ny;
            }
            verts.push_back({SDL_FPoint{cur.x + nx * off0, cur.y + ny * off0}, edgeZero, SDL_FPoint{0, 0}});
            verts.push_back({SDL_FPoint{cur.x + nx * off1, cur.y + ny * off1}, color, SDL_FPoint{0, 0}});
            verts.push_back({SDL_FPoint{cur.x + nx * off2, cur.y + ny * off2}, color, SDL_FPoint{0, 0}});
            verts.push_back({SDL_FPoint{cur.x + nx * off3, cur.y + ny * off3}, edgeZero, SDL_FPoint{0, 0}});
        }
        std::vector<int> idx;
        idx.reserve(kSteps * 18);
        for (int i = 0; i < kSteps; ++i) {
            const int b0 = i * 4;
            const int b1 = (i + 1) * 4;
            for (int band = 0; band < 3; ++band) {
                const int v0 = b0 + band;
                const int v1 = b0 + band + 1;
                const int v2 = b1 + band;
                const int v3 = b1 + band + 1;
                idx.push_back(v0);
                idx.push_back(v1);
                idx.push_back(v2);
                idx.push_back(v2);
                idx.push_back(v1);
                idx.push_back(v3);
            }
        }
        SDL_RenderGeometry(r, nullptr, verts.data(), static_cast<int>(verts.size()), idx.data(), static_cast<int>(idx.size()));
    }
}

void drawDownloadIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color) {
    const float cx = box.x + box.w * 0.5f;
    const float y0 = box.y + box.h * 0.18f;
    const float yTip = box.y + box.h * 0.64f;
    const float yBot = box.y + box.h * 0.82f;
    drawLineThick(r, cx, y0, cx, yTip, 2.0f, color);
    drawLineThick(r, cx - 5.0f, yTip - 5.0f, cx, yTip, 2.0f, color);
    drawLineThick(r, cx + 5.0f, yTip - 5.0f, cx, yTip, 2.0f, color);
    drawLineThick(r, box.x + box.w * 0.2f, yBot - 4.0f, box.x + box.w * 0.2f, yBot, 2.0f, color);
    drawLineThick(r, box.x + box.w * 0.2f, yBot, box.x + box.w * 0.8f, yBot, 2.0f, color);
    drawLineThick(r, box.x + box.w * 0.8f, yBot - 4.0f, box.x + box.w * 0.8f, yBot, 2.0f, color);
}

void drawDownloadedCheckIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color) {
    const float x = static_cast<float>(box.x);
    const float y = static_cast<float>(box.y);
    const float w = static_cast<float>(box.w);
    const float h = static_cast<float>(box.h);
    drawLineThick(r, x + w * 0.22f, y + h * 0.48f, x + w * 0.42f, y + h * 0.68f, 2.2f, color);
    drawLineThick(r, x + w * 0.42f, y + h * 0.68f, x + w * 0.82f, y + h * 0.25f, 2.2f, color);
    drawLineThick(r, x + w * 0.18f, y + h * 0.84f, x + w * 0.82f, y + h * 0.84f, 2.0f, color);
}

void drawQueueListIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color) {
    const float xDot = box.x + box.w * 0.18f;
    const float x0 = box.x + box.w * 0.34f;
    const float x1 = box.x + box.w * 0.86f;
    for (int i = 0; i < 3; ++i) {
        const float y = box.y + box.h * (0.26f + i * 0.24f);
        fillCircleAA(r, xDot, y, 1.3f, color);
        drawLineThick(r, x0, y, x1, y, 2.0f, color);
    }
}

void drawPlusIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color) {
    const float cx = box.x + box.w * 0.5f;
    const float cy = box.y + box.h * 0.5f;
    const float half = std::min(box.w, box.h) * 0.32f;
    drawLineThick(r, cx, cy - half, cx, cy + half, 3.0f, color);
    drawLineThick(r, cx - half, cy, cx + half, cy, 3.0f, color);
}

void drawLinkIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color) {
    const float cx = box.x + box.w * 0.5f;
    const float cy = box.y + box.h * 0.5f;
    const float s = std::min(box.w, box.h) * 0.22f;
    drawLineThick(r, cx - s * 1.4f, cy + s * 0.4f, cx - s * 0.2f, cy - s * 0.8f, 2.6f, color);
    drawLineThick(r, cx + s * 0.2f, cy + s * 0.8f, cx + s * 1.4f, cy - s * 0.4f, 2.6f, color);
    drawLineThick(r, cx - s * 0.5f, cy + s * 0.5f, cx + s * 0.5f, cy - s * 0.5f, 2.4f, color);
    drawArcRingAA(r, cx + s * 0.7f, cy - s * 0.7f, s * 0.45f, s * 0.8f, -kPi * 0.75f, kPi * 0.35f, color);
    drawArcRingAA(r, cx - s * 0.7f, cy + s * 0.7f, s * 0.45f, s * 0.8f, kPi * 0.25f, kPi * 1.35f, color);
}

void drawCompassIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color) {
    const float cx = box.x + box.w * 0.5f;
    const float cy = box.y + box.h * 0.5f;
    const float rad = std::min(box.w, box.h) * 0.42f;
    drawRingAA(r, cx, cy, rad - 1.6f, rad, color);
    SDL_Vertex needle[4] = {
        {SDL_FPoint{cx + rad * 0.45f, cy - rad * 0.45f}, color, SDL_FPoint{0, 0}},
        {SDL_FPoint{cx + rad * 0.14f, cy + rad * 0.14f}, color, SDL_FPoint{0, 0}},
        {SDL_FPoint{cx - rad * 0.45f, cy + rad * 0.45f}, color, SDL_FPoint{0, 0}},
        {SDL_FPoint{cx - rad * 0.14f, cy - rad * 0.14f}, color, SDL_FPoint{0, 0}},
    };
    int idx[6] = {0, 1, 2, 0, 2, 3};
    SDL_RenderGeometry(r, nullptr, needle, 4, idx, 6);
}

void drawSettingsIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color) {
    const float cx = box.x + box.w * 0.5f;
    const float cy = box.y + box.h * 0.5f;
    const float rad = std::min(box.w, box.h) * 0.40f;
    drawRingAA(r, cx, cy, rad * 0.52f, rad * 0.78f, color);
    for (int i = 0; i < 8; ++i) {
        const float a = static_cast<float>(i) * kPi / 4.0f;
        const float ix = cx + std::cos(a) * rad * 0.70f;
        const float iy = cy + std::sin(a) * rad * 0.70f;
        const float ox = cx + std::cos(a) * rad;
        const float oy = cy + std::sin(a) * rad;
        drawLineThick(r, ix, iy, ox, oy, std::max(1.5f, rad * 0.22f), color);
    }
}

void drawPlayIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color) {
    const float x0 = box.x + box.w * 0.28f;
    const float x1 = box.x + box.w * 0.78f;
    const float y0 = box.y + box.h * 0.20f;
    const float y1 = box.y + box.h * 0.80f;
    SDL_Vertex v[3] = {
        {SDL_FPoint{x0, y0}, color, SDL_FPoint{0, 0}},
        {SDL_FPoint{x1, (y0 + y1) * 0.5f}, color, SDL_FPoint{0, 0}},
        {SDL_FPoint{x0, y1}, color, SDL_FPoint{0, 0}},
    };
    SDL_RenderGeometry(r, nullptr, v, 3, nullptr, 0);
}

void drawPauseIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color) {
    const int barW = std::max(3, box.w / 5);
    const int gap = std::max(3, box.w / 6);
    const int totalW = barW * 2 + gap;
    const int x0 = box.x + (box.w - totalW) / 2;
    const int y0 = box.y + box.h / 5;
    const int h = box.h * 3 / 5;
    fillRect(r, {x0, y0, barW, h}, color);
    fillRect(r, {x0 + barW + gap, y0, barW, h}, color);
}

void drawPrevIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color) {
    const int barW = std::max(2, box.w / 8);
    const int barX = box.x + box.w / 5;
    const int y0 = box.y + box.h / 4;
    const int h = box.h / 2;
    fillRect(r, {barX, y0, barW, h}, color);
    const float xRight = box.x + box.w * 0.8f;
    const float xTip = static_cast<float>(barX + barW + 1);
    SDL_Vertex v[3] = {
        {SDL_FPoint{xRight, static_cast<float>(y0)}, color, SDL_FPoint{0, 0}},
        {SDL_FPoint{xTip, y0 + h * 0.5f}, color, SDL_FPoint{0, 0}},
        {SDL_FPoint{xRight, static_cast<float>(y0 + h)}, color, SDL_FPoint{0, 0}},
    };
    SDL_RenderGeometry(r, nullptr, v, 3, nullptr, 0);
}

void drawNextIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color) {
    const int barW = std::max(2, box.w / 8);
    const int barX = box.x + box.w * 4 / 5 - barW;
    const int y0 = box.y + box.h / 4;
    const int h = box.h / 2;
    fillRect(r, {barX, y0, barW, h}, color);
    const float xLeft = box.x + box.w * 0.2f;
    const float xTip = static_cast<float>(barX - 1);
    SDL_Vertex v[3] = {
        {SDL_FPoint{xLeft, static_cast<float>(y0)}, color, SDL_FPoint{0, 0}},
        {SDL_FPoint{xTip, y0 + h * 0.5f}, color, SDL_FPoint{0, 0}},
        {SDL_FPoint{xLeft, static_cast<float>(y0 + h)}, color, SDL_FPoint{0, 0}},
    };
    SDL_RenderGeometry(r, nullptr, v, 3, nullptr, 0);
}

void drawExpandIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color) {
    const float x0 = box.x + box.w * 0.18f;
    const float x1 = box.x + box.w * 0.82f;
    const float y0 = box.y + box.h * 0.18f;
    const float y1 = box.y + box.h * 0.82f;
    drawLineThick(r, x1, y0, x1 - 4.5f, y0, 1.8f, color);
    drawLineThick(r, x1, y0, x1, y0 + 4.5f, 1.8f, color);
    drawLineThick(r, x1, y0, x1 - 5.5f, y0 + 5.5f, 1.8f, color);
    drawLineThick(r, x0, y1, x0 + 4.5f, y1, 1.8f, color);
    drawLineThick(r, x0, y1, x0, y1 - 4.5f, 1.8f, color);
    drawLineThick(r, x0, y1, x0 + 5.5f, y1 - 5.5f, 1.8f, color);
}

void drawCloseIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color, float stroke) {
    const float x0 = box.x + box.w * 0.24f;
    const float x1 = box.x + box.w * 0.76f;
    const float y0 = box.y + box.h * 0.24f;
    const float y1 = box.y + box.h * 0.76f;
    drawLineThick(r, x0, y0, x1, y1, stroke, color);
    drawLineThick(r, x1, y0, x0, y1, stroke, color);
}

void drawUpArrowIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color, float stroke) {
    const float cx = box.x + box.w * 0.5f;
    const float cy = box.y + box.h * 0.5f;
    const float hw = std::min(box.w, box.h) * 0.28f;
    const float hh = std::min(box.w, box.h) * 0.16f;
    const float dy = stroke * 0.72f;
    SDL_Vertex v[6] = {
        {SDL_FPoint{cx - hw, cy + hh - dy}, color, SDL_FPoint{0, 0}},
        {SDL_FPoint{cx, cy - hh - dy * 0.4f}, color, SDL_FPoint{0, 0}},
        {SDL_FPoint{cx + hw, cy + hh - dy}, color, SDL_FPoint{0, 0}},
        {SDL_FPoint{cx - hw, cy + hh + dy * 0.7f}, color, SDL_FPoint{0, 0}},
        {SDL_FPoint{cx, cy - hh + dy * 1.3f}, color, SDL_FPoint{0, 0}},
        {SDL_FPoint{cx + hw, cy + hh + dy * 0.7f}, color, SDL_FPoint{0, 0}},
    };
    int idx[12] = {0, 1, 4, 0, 4, 3, 1, 2, 5, 1, 5, 4};
    SDL_RenderGeometry(r, nullptr, v, 6, idx, 12);
}

void drawDownArrowIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color, float stroke) {
    const float cx = box.x + box.w * 0.5f;
    const float cy = box.y + box.h * 0.5f;
    const float hw = std::min(box.w, box.h) * 0.28f;
    const float hh = std::min(box.w, box.h) * 0.16f;
    const float dy = stroke * 0.72f;
    SDL_Vertex v[6] = {
        {SDL_FPoint{cx - hw, cy - hh - dy * 0.7f}, color, SDL_FPoint{0, 0}},
        {SDL_FPoint{cx, cy + hh - dy * 1.3f}, color, SDL_FPoint{0, 0}},
        {SDL_FPoint{cx + hw, cy - hh - dy * 0.7f}, color, SDL_FPoint{0, 0}},
        {SDL_FPoint{cx - hw, cy - hh + dy}, color, SDL_FPoint{0, 0}},
        {SDL_FPoint{cx, cy + hh + dy * 0.4f}, color, SDL_FPoint{0, 0}},
        {SDL_FPoint{cx + hw, cy - hh + dy}, color, SDL_FPoint{0, 0}},
    };
    int idx[12] = {0, 1, 4, 0, 4, 3, 1, 2, 5, 1, 5, 4};
    SDL_RenderGeometry(r, nullptr, v, 6, idx, 12);
}

void drawRightArrowIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color, float stroke) {
    const float cx = box.x + box.w * 0.5f;
    const float cy = box.y + box.h * 0.5f;
    const float s = std::min(box.w, box.h) * 0.34f;
    drawLineThick(r, cx - s, cy, cx + s, cy, stroke, color);
    drawLineThick(r, cx, cy - s, cx + s, cy, stroke, color);
    drawLineThick(r, cx, cy + s, cx + s, cy, stroke, color);
}

void drawOmnitrixHourglass(SDL_Renderer* r, float cx, float cy, float radius, SDL_Color color) {
    // Geometric Omnitrix hourglass matching SVG: M5 3h14l-5.5 9L19 21H5l5.5-9L5 3z
    const float topW = radius * 0.85f;
    const float waistW = radius * 0.18f;
    const float h = radius * 0.92f;
    SDL_Vertex topTri[3] = {
        {SDL_FPoint{cx - topW, cy - h}, color, SDL_FPoint{0, 0}},
        {SDL_FPoint{cx + topW, cy - h}, color, SDL_FPoint{0, 0}},
        {SDL_FPoint{cx, cy + h * 0.08f}, color, SDL_FPoint{0, 0}},
    };
    SDL_Vertex botTri[3] = {
        {SDL_FPoint{cx, cy - h * 0.08f}, color, SDL_FPoint{0, 0}},
        {SDL_FPoint{cx + topW, cy + h}, color, SDL_FPoint{0, 0}},
        {SDL_FPoint{cx - topW, cy + h}, color, SDL_FPoint{0, 0}},
    };
    SDL_RenderGeometry(r, nullptr, topTri, 3, nullptr, 0);
    SDL_RenderGeometry(r, nullptr, botTri, 3, nullptr, 0);
    fillRect(r, {static_cast<int>(cx - waistW), static_cast<int>(cy - 2),
                 static_cast<int>(waistW * 2), 4}, color);
}

void drawCoverArt(SDL_Renderer* r, SDL_Rect rect, SDL_Texture* tex, const Track& track,
                  size_t colorSeed, const MetroFonts& fonts, bool showGeometricLabel,
                  bool drawInnerOutline) {
    if (rect.w <= 0 || rect.h <= 0) return;
    if (tex != nullptr) {
        int texW = 0, texH = 0;
        if (SDL_QueryTexture(tex, nullptr, nullptr, &texW, &texH) == 0 && texW > 0 && texH > 0) {
            const float targetAspect = static_cast<float>(rect.w) / static_cast<float>(rect.h);
            const float texAspect = static_cast<float>(texW) / static_cast<float>(texH);
            SDL_Rect src{0, 0, texW, texH};
            if (texAspect > targetAspect) {
                const int cw = static_cast<int>(texH * targetAspect);
                src.x = (texW - cw) / 2;
                src.w = std::max(1, cw);
            } else {
                const int ch = static_cast<int>(texW / targetAspect);
                src.y = (texH - ch) / 2;
                src.h = std::max(1, ch);
            }
            SDL_RenderCopy(r, tex, &src, &rect);
            return;
        }
    }

    // Procedural Lumia geometric mosaic cover art (pure 0px Metro planes)
    size_t h = 2166136261u ^ (colorSeed * 16777619u);
    for (unsigned char c : track.id) {
        h ^= c;
        h *= 16777619u;
    }
    const SDL_Color base = lumiaColorForId(track.id, colorSeed);
    const SDL_Color deep = modulateColor(base, 0.34f);
    SDL_Color accent = lumiaColor(h + 2);
    if (accent.r == base.r && accent.g == base.g && accent.b == base.b) {
        accent = lumiaColor(h + 3);
    }
    fillGradRect(r, rect, deep, base);

    const float rx = static_cast<float>(rect.x);
    const float ry = static_cast<float>(rect.y);
    const float rw = static_cast<float>(rect.w);
    const float rh = static_cast<float>(rect.h);
    const size_t variant = h % 3;

    // Sharp diagonal fold plane
    const SDL_Color shadow{0, 0, 0, 74};
    if (variant == 0) {
        SDL_Vertex tri[3] = {
            {SDL_FPoint{rx, ry + rh * 0.28f}, shadow, {}},
            {SDL_FPoint{rx + rw, ry + rh * 0.78f}, shadow, {}},
            {SDL_FPoint{rx, ry + rh}, shadow, {}},
        };
        SDL_RenderGeometry(r, nullptr, tri, 3, nullptr, 0);
        SDL_Vertex tri2[3] = {
            {SDL_FPoint{rx + rw, ry + rh * 0.78f}, shadow, {}},
            {SDL_FPoint{rx + rw, ry + rh}, shadow, {}},
            {SDL_FPoint{rx, ry + rh}, shadow, {}},
        };
        SDL_RenderGeometry(r, nullptr, tri2, 3, nullptr, 0);
    } else if (variant == 1) {
        SDL_Vertex tri[3] = {
            {SDL_FPoint{rx + rw * 0.18f, ry}, shadow, {}},
            {SDL_FPoint{rx + rw, ry}, shadow, {}},
            {SDL_FPoint{rx + rw, ry + rh * 0.82f}, shadow, {}},
        };
        SDL_RenderGeometry(r, nullptr, tri, 3, nullptr, 0);
    } else {
        SDL_Vertex tri[3] = {
            {SDL_FPoint{rx + rw, ry + rh * 0.25f}, shadow, {}},
            {SDL_FPoint{rx + rw, ry + rh}, shadow, {}},
            {SDL_FPoint{rx + rw * 0.22f, ry + rh}, shadow, {}},
        };
        SDL_RenderGeometry(r, nullptr, tri, 3, nullptr, 0);
    }

    // Modular Lumia accent blocks (sharp 0px geometry)
    const int bx = (variant == 1) ? rect.x + rect.w / 10 : rect.x + (rect.w * 52) / 100;
    const int by = (variant == 2) ? rect.y + rect.h / 8 : rect.y + (rect.h * 52) / 100;
    const int bw = std::max(4, (rect.w * 36) / 100);
    const int bh = std::max(4, (rect.h * 36) / 100);
    fillRect(r, {bx, by, std::min(bw, rect.x + rect.w - bx), std::min(bh, rect.y + rect.h - by)},
             withAlpha(accent, 148));

    const int lx = (variant == 2) ? rect.x + (rect.w * 46) / 100 : rect.x + rect.w / 6;
    const int ly = (variant == 0) ? rect.y + rect.h / 6 : rect.y + (rect.h * 58) / 100;
    const int lw = std::max(4, (rect.w * 42) / 100);
    const int lh = std::max(3, (rect.h * 18) / 100);
    fillRect(r, {lx, ly, std::min(lw, rect.x + rect.w - lx), std::min(lh, rect.y + rect.h - ly)},
             withAlpha(kWhite, 34));

    // Crisp inner Metro hairline
    if (drawInnerOutline && rect.w >= 48) {
        drawRectOutline(r, {rect.x + 3, rect.y + 3, rect.w - 6, rect.h - 6}, 1, withAlpha(kWhite, 42));
    }

    if (showGeometricLabel && rect.w >= 80 && !track.title.empty()) {
        const std::string tag = fonts.semi11.fit(toUpperAscii(track.title), rect.w - 14);
        fonts.semi11.draw(r, tag, rect.x + 7, rect.y + rect.h - 19, kWhite);
    }
}

}  // namespace resona::ui::metro

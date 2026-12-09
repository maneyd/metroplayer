#include "ui/metro_svg.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>

namespace resona::ui::metro {

namespace {

std::vector<std::string> svgIconCandidates(const std::string& fileName) {
    std::vector<std::string> out;
    out.reserve(6);
    if (const char* dir = std::getenv("METRO_ICON_DIR"); dir != nullptr && *dir != '\0') {
        out.push_back((std::filesystem::path(dir) / fileName).string());
    }
    if (char* base = SDL_GetBasePath(); base != nullptr) {
        const std::filesystem::path exeDir(base);
        SDL_free(base);
        out.push_back((exeDir / "assets" / "icons" / fileName).string());
        out.push_back((exeDir / ".." / "share" / "metroplayer" / "icons" / fileName).string());
        out.push_back((exeDir / ".." / "assets" / "icons" / fileName).string());
    }
#ifdef METRO_ASSET_DIR
    out.push_back((std::filesystem::path(METRO_ASSET_DIR) / "icons" / fileName).string());
#endif
    out.push_back((std::filesystem::path("assets") / "icons" / fileName).string());
    return out;
}

std::string findFirstSvg(const std::string& fileName) {
    for (const auto& p : svgIconCandidates(fileName)) {
        std::ifstream f(p, std::ios::binary);
        if (f.good()) return p;
    }
    return {};
}

std::string getAttr(const std::string& tag, const std::string& key) {
    size_t pos = 0;
    while (pos < tag.size()) {
        const size_t found = tag.find(key, pos);
        if (found == std::string::npos) return {};
        if (found > 0 && !std::isspace(static_cast<unsigned char>(tag[found - 1]))) {
            pos = found + 1;
            continue;
        }
        size_t i = found + key.size();
        while (i < tag.size() && std::isspace(static_cast<unsigned char>(tag[i]))) ++i;
        if (i >= tag.size() || tag[i] != '=') {
            pos = found + 1;
            continue;
        }
        ++i;
        while (i < tag.size() && std::isspace(static_cast<unsigned char>(tag[i]))) ++i;
        if (i >= tag.size()) return {};
        const char quote = tag[i];
        if (quote != '"' && quote != '\'') {
            pos = found + 1;
            continue;
        }
        ++i;
        const size_t end = tag.find(quote, i);
        if (end == std::string::npos) return {};
        return tag.substr(i, end - i);
    }
    return {};
}

float parseFloatOr(const std::string& s, float fallback) {
    if (s.empty()) return fallback;
    char* end = nullptr;
    const float v = std::strtof(s.c_str(), &end);
    return (end != s.c_str()) ? v : fallback;
}

bool paintIsActive(const std::string& val, bool fallback) {
    if (val.empty()) return fallback;
    return val != "none" && val != "transparent";
}

std::vector<float> parseFloatList(const std::string& s) {
    std::vector<float> out;
    size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() &&
               (std::isspace(static_cast<unsigned char>(s[i])) || s[i] == ',')) {
            ++i;
        }
        if (i >= s.size()) break;
        char* end = nullptr;
        const float v = std::strtof(s.c_str() + i, &end);
        if (end == s.c_str() + i) {
            ++i;
            continue;
        }
        out.push_back(v);
        i = static_cast<size_t>(end - s.c_str());
    }
    return out;
}

bool readNextSvgNumber(const std::string& d, size_t& i, float& out) {
    while (i < d.size() &&
           (std::isspace(static_cast<unsigned char>(d[i])) || d[i] == ',')) {
        ++i;
    }
    if (i >= d.size()) return false;
    const size_t start = i;
    if (d[i] == '+' || d[i] == '-') ++i;
    bool sawDigit = false;
    bool sawDot = false;
    while (i < d.size()) {
        const char ch = d[i];
        if (std::isdigit(static_cast<unsigned char>(ch))) {
            sawDigit = true;
            ++i;
        } else if (ch == '.' && !sawDot) {
            sawDot = true;
            ++i;
        } else if ((ch == 'e' || ch == 'E') && sawDigit) {
            ++i;
            if (i < d.size() && (d[i] == '+' || d[i] == '-')) ++i;
        } else {
            break;
        }
    }
    if (!sawDigit) {
        i = start;
        return false;
    }
    out = std::strtof(d.substr(start, i - start).c_str(), nullptr);
    return true;
}

template <typename SubpathT, typename PointT>
void flattenCubic(std::vector<PointT>& pts, PointT p0, PointT p1, PointT p2, PointT p3) {
    constexpr int kSteps = 24;
    for (int s = 1; s <= kSteps; ++s) {
        const float t = static_cast<float>(s) / static_cast<float>(kSteps);
        const float u = 1.0f - t;
        const float x = u * u * u * p0.x + 3.0f * u * u * t * p1.x +
                        3.0f * u * t * t * p2.x + t * t * t * p3.x;
        const float y = u * u * u * p0.y + 3.0f * u * u * t * p1.y +
                        3.0f * u * t * t * p2.y + t * t * t * p3.y;
        pts.push_back({x, y});
    }
    (void)sizeof(SubpathT);
}

template <typename PointT>
void flattenQuad(std::vector<PointT>& pts, PointT p0, PointT p1, PointT p2) {
    constexpr int kSteps = 16;
    for (int s = 1; s <= kSteps; ++s) {
        const float t = static_cast<float>(s) / static_cast<float>(kSteps);
        const float u = 1.0f - t;
        const float x = u * u * p0.x + 2.0f * u * t * p1.x + t * t * p2.x;
        const float y = u * u * p0.y + 2.0f * u * t * p1.y + t * t * p2.y;
        pts.push_back({x, y});
    }
}

template <typename SubpathT, typename PointT>
std::vector<SubpathT> parseSvgPath(const std::string& d) {
    std::vector<SubpathT> subpaths;
    SubpathT cur;
    PointT curPt{0.0f, 0.0f};
    PointT startPt{0.0f, 0.0f};
    PointT lastCubicCtrl{0.0f, 0.0f};
    PointT lastQuadCtrl{0.0f, 0.0f};
    char prevCmd = 0;
    char cmd = 0;
    size_t i = 0;

    auto flushCurrent = [&]() {
        if (!cur.pts.empty()) {
            subpaths.push_back(std::move(cur));
            cur = SubpathT{};
        }
    };

    while (i < d.size()) {
        while (i < d.size() &&
               (std::isspace(static_cast<unsigned char>(d[i])) || d[i] == ',')) {
            ++i;
        }
        if (i >= d.size()) break;

        if (std::isalpha(static_cast<unsigned char>(d[i]))) {
            cmd = d[i++];
        } else if (cmd == 0) {
            break;
        } else if (cmd == 'M') {
            cmd = 'L';
        } else if (cmd == 'm') {
            cmd = 'l';
        }

        const bool rel = (std::islower(static_cast<unsigned char>(cmd)) != 0);
        const char upper = static_cast<char>(std::toupper(static_cast<unsigned char>(cmd)));

        if (upper == 'Z') {
            cur.closed = true;
            curPt = startPt;
            flushCurrent();
            prevCmd = cmd;
            cmd = 0;
            continue;
        }

        if (upper == 'M') {
            float x = 0.0f, y = 0.0f;
            if (!readNextSvgNumber(d, i, x) || !readNextSvgNumber(d, i, y)) break;
            if (rel) {
                x += curPt.x;
                y += curPt.y;
            }
            flushCurrent();
            cur.pts.push_back({x, y});
            curPt = {x, y};
            startPt = curPt;
            prevCmd = cmd;
            continue;
        }

        if (upper == 'L') {
            float x = 0.0f, y = 0.0f;
            if (!readNextSvgNumber(d, i, x) || !readNextSvgNumber(d, i, y)) break;
            if (rel) {
                x += curPt.x;
                y += curPt.y;
            }
            if (cur.pts.empty()) cur.pts.push_back(curPt);
            cur.pts.push_back({x, y});
            curPt = {x, y};
            prevCmd = cmd;
            continue;
        }

        if (upper == 'H') {
            float x = 0.0f;
            if (!readNextSvgNumber(d, i, x)) break;
            if (rel) x += curPt.x;
            if (cur.pts.empty()) cur.pts.push_back(curPt);
            curPt.x = x;
            cur.pts.push_back(curPt);
            prevCmd = cmd;
            continue;
        }

        if (upper == 'V') {
            float y = 0.0f;
            if (!readNextSvgNumber(d, i, y)) break;
            if (rel) y += curPt.y;
            if (cur.pts.empty()) cur.pts.push_back(curPt);
            curPt.y = y;
            cur.pts.push_back(curPt);
            prevCmd = cmd;
            continue;
        }

        if (upper == 'C') {
            float x1 = 0, y1 = 0, x2 = 0, y2 = 0, x = 0, y = 0;
            if (!readNextSvgNumber(d, i, x1) || !readNextSvgNumber(d, i, y1) ||
                !readNextSvgNumber(d, i, x2) || !readNextSvgNumber(d, i, y2) ||
                !readNextSvgNumber(d, i, x) || !readNextSvgNumber(d, i, y)) {
                break;
            }
            if (rel) {
                x1 += curPt.x; y1 += curPt.y;
                x2 += curPt.x; y2 += curPt.y;
                x += curPt.x;  y += curPt.y;
            }
            if (cur.pts.empty()) cur.pts.push_back(curPt);
            flattenCubic<SubpathT>(cur.pts, curPt, PointT{x1, y1}, PointT{x2, y2}, PointT{x, y});
            lastCubicCtrl = {x2, y2};
            curPt = {x, y};
            prevCmd = cmd;
            continue;
        }

        if (upper == 'S') {
            float x2 = 0, y2 = 0, x = 0, y = 0;
            if (!readNextSvgNumber(d, i, x2) || !readNextSvgNumber(d, i, y2) ||
                !readNextSvgNumber(d, i, x) || !readNextSvgNumber(d, i, y)) {
                break;
            }
            if (rel) {
                x2 += curPt.x; y2 += curPt.y;
                x += curPt.x;  y += curPt.y;
            }
            const char pUp = static_cast<char>(std::toupper(static_cast<unsigned char>(prevCmd)));
            PointT x1y1 = (pUp == 'C' || pUp == 'S')
                              ? PointT{2.0f * curPt.x - lastCubicCtrl.x, 2.0f * curPt.y - lastCubicCtrl.y}
                              : curPt;
            if (cur.pts.empty()) cur.pts.push_back(curPt);
            flattenCubic<SubpathT>(cur.pts, curPt, x1y1, PointT{x2, y2}, PointT{x, y});
            lastCubicCtrl = {x2, y2};
            curPt = {x, y};
            prevCmd = cmd;
            continue;
        }

        if (upper == 'Q') {
            float x1 = 0, y1 = 0, x = 0, y = 0;
            if (!readNextSvgNumber(d, i, x1) || !readNextSvgNumber(d, i, y1) ||
                !readNextSvgNumber(d, i, x) || !readNextSvgNumber(d, i, y)) {
                break;
            }
            if (rel) {
                x1 += curPt.x; y1 += curPt.y;
                x += curPt.x;  y += curPt.y;
            }
            if (cur.pts.empty()) cur.pts.push_back(curPt);
            flattenQuad(cur.pts, curPt, PointT{x1, y1}, PointT{x, y});
            lastQuadCtrl = {x1, y1};
            curPt = {x, y};
            prevCmd = cmd;
            continue;
        }

        if (upper == 'T') {
            float x = 0, y = 0;
            if (!readNextSvgNumber(d, i, x) || !readNextSvgNumber(d, i, y)) break;
            if (rel) {
                x += curPt.x;
                y += curPt.y;
            }
            const char pUp = static_cast<char>(std::toupper(static_cast<unsigned char>(prevCmd)));
            PointT ctrl = (pUp == 'Q' || pUp == 'T')
                              ? PointT{2.0f * curPt.x - lastQuadCtrl.x, 2.0f * curPt.y - lastQuadCtrl.y}
                              : curPt;
            if (cur.pts.empty()) cur.pts.push_back(curPt);
            flattenQuad(cur.pts, curPt, ctrl, PointT{x, y});
            lastQuadCtrl = ctrl;
            curPt = {x, y};
            prevCmd = cmd;
            continue;
        }

        float discard = 0.0f;
        if (!readNextSvgNumber(d, i, discard)) break;
    }

    flushCurrent();
    return subpaths;
}

float distSqToSegment(float px, float py, float x0, float y0, float x1, float y1) {
    const float vx = x1 - x0;
    const float vy = y1 - y0;
    const float wx = px - x0;
    const float wy = py - y0;
    const float c2 = vx * vx + vy * vy;
    if (c2 <= 1e-8f) {
        return wx * wx + wy * wy;
    }
    const float t = std::clamp((wx * vx + wy * vy) / c2, 0.0f, 1.0f);
    const float dx = px - (x0 + t * vx);
    const float dy = py - (y0 + t * vy);
    return dx * dx + dy * dy;
}

template <typename SubpathT>
bool pointInSubpathsNonZero(float x, float y, const std::vector<SubpathT>& subpaths) {
    int winding = 0;
    for (const auto& sp : subpaths) {
        if (sp.pts.size() < 3) continue;
        const size_t n = sp.pts.size();
        for (size_t i = 0; i < n; ++i) {
            const auto& a = sp.pts[i];
            const auto& b = sp.pts[(i + 1) % n];
            if (a.y <= y) {
                if (b.y > y) {
                    const float isLeft = (b.x - a.x) * (y - a.y) - (x - a.x) * (b.y - a.y);
                    if (isLeft > 0.0f) ++winding;
                }
            } else {
                if (b.y <= y) {
                    const float isLeft = (b.x - a.x) * (y - a.y) - (x - a.x) * (b.y - a.y);
                    if (isLeft < 0.0f) --winding;
                }
            }
        }
    }
    return winding != 0;
}

template <typename SubpathT>
bool strokeHitsSubpaths(float x, float y, const std::vector<SubpathT>& subpaths, float halfW) {
    const float limitSq = halfW * halfW;
    for (const auto& sp : subpaths) {
        if (sp.pts.size() < 2) continue;
        const size_t n = sp.pts.size();
        const size_t segCount = sp.closed ? n : (n - 1);
        for (size_t i = 0; i < segCount; ++i) {
            const auto& a = sp.pts[i];
            const auto& b = sp.pts[(i + 1) % n];
            if (distSqToSegment(x, y, a.x, a.y, b.x, b.y) <= limitSq) return true;
        }
    }
    return false;
}

}  // namespace

bool MetroSvgIcons::load(SDL_Renderer* renderer) {
    (void)renderer;
    destroy();
    docs_.clear();
    static constexpr const char* kNames[] = {
        "playlists", "favourites", "search", "history", "local", "shuffle",
    };
    bool ok = true;
    for (const char* name : kNames) {
        ok &= loadIconFile(name);
    }
    return ok;
}

bool MetroSvgIcons::loadIconFile(const std::string& name) {
    const std::string path = findFirstSvg(name + ".svg");
    if (path.empty()) return false;
    std::ifstream f(path, std::ios::binary);
    if (!f.good()) return false;
    std::string xml((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (xml.empty()) return false;

    Document doc;
    bool rootFill = true;
    bool rootStroke = false;
    float rootStrokeW = 2.0f;

    size_t pos = 0;
    while (pos < xml.size()) {
        const size_t lt = xml.find('<', pos);
        if (lt == std::string::npos) break;
        const size_t gt = xml.find('>', lt + 1);
        if (gt == std::string::npos) break;
        pos = gt + 1;

        const std::string tag = xml.substr(lt + 1, gt - lt - 1);
        if (tag.empty() || tag[0] == '/' || tag[0] == '?' || tag[0] == '!') continue;

        size_t nameEnd = 0;
        while (nameEnd < tag.size() &&
               !std::isspace(static_cast<unsigned char>(tag[nameEnd])) &&
               tag[nameEnd] != '/') {
            ++nameEnd;
        }
        const std::string el = tag.substr(0, nameEnd);
        if (el == "svg") {
            const auto vb = parseFloatList(getAttr(tag, "viewBox"));
            if (vb.size() >= 4 && vb[2] > 0.0f && vb[3] > 0.0f) {
                doc.vx = vb[0];
                doc.vy = vb[1];
                doc.vw = vb[2];
                doc.vh = vb[3];
            }
            rootFill = paintIsActive(getAttr(tag, "fill"), true);
            const std::string sAttr = getAttr(tag, "stroke");
            if (!sAttr.empty()) rootStroke = paintIsActive(sAttr, false);
            rootStrokeW = parseFloatOr(getAttr(tag, "stroke-width"), rootStrokeW);
            continue;
        }

        Shape shape;
        shape.hasFill = paintIsActive(getAttr(tag, "fill"), rootFill);
        shape.hasStroke = paintIsActive(getAttr(tag, "stroke"), rootStroke);
        shape.strokeWidth = parseFloatOr(getAttr(tag, "stroke-width"), rootStrokeW);
        const float pad = shape.hasStroke ? (shape.strokeWidth * 0.5f + 0.25f) : 0.25f;

        if (el == "circle") {
            shape.kind = Shape::Kind::Circle;
            shape.cx = parseFloatOr(getAttr(tag, "cx"), 0.0f);
            shape.cy = parseFloatOr(getAttr(tag, "cy"), 0.0f);
            shape.r = parseFloatOr(getAttr(tag, "r"), 0.0f);
            shape.minX = shape.cx - shape.r - pad;
            shape.maxX = shape.cx + shape.r + pad;
            shape.minY = shape.cy - shape.r - pad;
            shape.maxY = shape.cy + shape.r + pad;
            doc.shapes.push_back(std::move(shape));
        } else if (el == "rect") {
            shape.kind = Shape::Kind::Rect;
            shape.rx = parseFloatOr(getAttr(tag, "x"), 0.0f);
            shape.ry = parseFloatOr(getAttr(tag, "y"), 0.0f);
            shape.rw = parseFloatOr(getAttr(tag, "width"), 0.0f);
            shape.rh = parseFloatOr(getAttr(tag, "height"), 0.0f);
            shape.subpaths.push_back({{{shape.rx, shape.ry},
                                      {shape.rx + shape.rw, shape.ry},
                                      {shape.rx + shape.rw, shape.ry + shape.rh},
                                      {shape.rx, shape.ry + shape.rh}},
                                     true});
            shape.minX = shape.rx - pad;
            shape.maxX = shape.rx + shape.rw + pad;
            shape.minY = shape.ry - pad;
            shape.maxY = shape.ry + shape.rh + pad;
            doc.shapes.push_back(std::move(shape));
        } else if (el == "line") {
            shape.kind = Shape::Kind::Path;
            shape.hasFill = false;
            const float x1 = parseFloatOr(getAttr(tag, "x1"), 0.0f);
            const float y1 = parseFloatOr(getAttr(tag, "y1"), 0.0f);
            const float x2 = parseFloatOr(getAttr(tag, "x2"), 0.0f);
            const float y2 = parseFloatOr(getAttr(tag, "y2"), 0.0f);
            shape.subpaths.push_back({{{x1, y1}, {x2, y2}}, false});
            shape.minX = std::min(x1, x2) - pad;
            shape.maxX = std::max(x1, x2) + pad;
            shape.minY = std::min(y1, y2) - pad;
            shape.maxY = std::max(y1, y2) + pad;
            doc.shapes.push_back(std::move(shape));
        } else if (el == "polyline" || el == "polygon") {
            shape.kind = Shape::Kind::Path;
            const bool isPolygon = (el == "polygon");
            if (!isPolygon && getAttr(tag, "fill").empty()) {
                shape.hasFill = false;
            }
            const auto coords = parseFloatList(getAttr(tag, "points"));
            Subpath sp;
            sp.closed = isPolygon;
            for (size_t k = 0; k + 1 < coords.size(); k += 2) {
                sp.pts.push_back({coords[k], coords[k + 1]});
            }
            if (!sp.pts.empty()) {
                shape.minX = sp.pts[0].x;
                shape.maxX = sp.pts[0].x;
                shape.minY = sp.pts[0].y;
                shape.maxY = sp.pts[0].y;
                for (const auto& p : sp.pts) {
                    shape.minX = std::min(shape.minX, p.x);
                    shape.maxX = std::max(shape.maxX, p.x);
                    shape.minY = std::min(shape.minY, p.y);
                    shape.maxY = std::max(shape.maxY, p.y);
                }
                shape.minX -= pad;
                shape.maxX += pad;
                shape.minY -= pad;
                shape.maxY += pad;
                shape.subpaths.push_back(std::move(sp));
                doc.shapes.push_back(std::move(shape));
            }
        } else if (el == "path") {
            shape.kind = Shape::Kind::Path;
            shape.subpaths = parseSvgPath<Subpath, Point>(getAttr(tag, "d"));
            if (!shape.subpaths.empty()) {
                bool first = true;
                for (const auto& sp : shape.subpaths) {
                    for (const auto& p : sp.pts) {
                        if (first) {
                            shape.minX = shape.maxX = p.x;
                            shape.minY = shape.maxY = p.y;
                            first = false;
                        } else {
                            shape.minX = std::min(shape.minX, p.x);
                            shape.maxX = std::max(shape.maxX, p.x);
                            shape.minY = std::min(shape.minY, p.y);
                            shape.maxY = std::max(shape.maxY, p.y);
                        }
                    }
                }
                if (!first) {
                    shape.minX -= pad;
                    shape.maxX += pad;
                    shape.minY -= pad;
                    shape.maxY += pad;
                    doc.shapes.push_back(std::move(shape));
                }
            }
        }
    }

    docs_[name] = std::move(doc);
    return !docs_[name].shapes.empty();
}

SDL_Texture* MetroSvgIcons::getOrRasterize(SDL_Renderer* renderer, const std::string& name, int w, int h) {
    if (!renderer || w <= 0 || h <= 0) return nullptr;
    const std::string key = name + "@" + std::to_string(w) + "x" + std::to_string(h);
    const auto cached = cache_.find(key);
    if (cached != cache_.end()) return cached->second;

    const auto docIt = docs_.find(name);
    if (docIt == docs_.end()) return nullptr;
    const Document& doc = docIt->second;

    const float scale = std::min(static_cast<float>(w) / doc.vw, static_cast<float>(h) / doc.vh);
    const float padX = (static_cast<float>(w) - doc.vw * scale) * 0.5f;
    const float padY = (static_cast<float>(h) - doc.vh * scale) * 0.5f;

    std::vector<uint8_t> pixels(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u, 0);
    constexpr int kSub = 4;
    static constexpr float kOffsets[kSub] = {0.125f, 0.375f, 0.625f, 0.875f};

    for (int py = 0; py < h; ++py) {
        for (int px = 0; px < w; ++px) {
            int hits = 0;
            for (int sy = 0; sy < kSub; ++sy) {
                const float svgY = doc.vy + (static_cast<float>(py) + kOffsets[sy] - padY) / scale;
                for (int sx = 0; sx < kSub; ++sx) {
                    const float svgX = doc.vx + (static_cast<float>(px) + kOffsets[sx] - padX) / scale;
                    bool hit = false;
                    for (const auto& shape : doc.shapes) {
                        if (svgX < shape.minX || svgX > shape.maxX || svgY < shape.minY || svgY > shape.maxY) {
                            continue;
                        }
                        if (shape.kind == Shape::Kind::Circle) {
                            const float dx = svgX - shape.cx;
                            const float dy = svgY - shape.cy;
                            const float d = std::sqrt(dx * dx + dy * dy);
                            if (shape.hasFill && d <= shape.r) hit = true;
                            if (!hit && shape.hasStroke && std::abs(d - shape.r) <= shape.strokeWidth * 0.5f) hit = true;
                        } else if (shape.kind == Shape::Kind::Rect) {
                            if (shape.hasFill && svgX >= shape.rx && svgX <= shape.rx + shape.rw &&
                                svgY >= shape.ry && svgY <= shape.ry + shape.rh) {
                                hit = true;
                            }
                            if (!hit && shape.hasStroke &&
                                strokeHitsSubpaths(svgX, svgY, shape.subpaths, shape.strokeWidth * 0.5f)) {
                                hit = true;
                            }
                        } else {
                            if (shape.hasFill && pointInSubpathsNonZero(svgX, svgY, shape.subpaths)) {
                                hit = true;
                            }
                            if (!hit && shape.hasStroke &&
                                strokeHitsSubpaths(svgX, svgY, shape.subpaths, shape.strokeWidth * 0.5f)) {
                                hit = true;
                            }
                        }
                        if (hit) break;
                    }
                    if (hit) ++hits;
                }
            }
            const size_t idx = (static_cast<size_t>(py) * static_cast<size_t>(w) + static_cast<size_t>(px)) * 4u;
            pixels[idx + 0] = 255;
            pixels[idx + 1] = 255;
            pixels[idx + 2] = 255;
            pixels[idx + 3] = static_cast<uint8_t>(std::lround(static_cast<float>(hits) * (255.0f / 16.0f)));
        }
    }

    SDL_Texture* tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, w, h);
    if (!tex) return nullptr;
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    SDL_UpdateTexture(tex, nullptr, pixels.data(), w * 4);
    cache_[key] = tex;
    return tex;
}

void MetroSvgIcons::draw(SDL_Renderer* renderer, const std::string& name, SDL_Rect dst, SDL_Color color) {
    if (!renderer || color.a == 0 || dst.w <= 0 || dst.h <= 0) return;
    SDL_Texture* tex = getOrRasterize(renderer, name, dst.w, dst.h);
    if (!tex) return;
    SDL_SetTextureColorMod(tex, color.r, color.g, color.b);
    SDL_SetTextureAlphaMod(tex, color.a);
    SDL_RenderCopy(renderer, tex, nullptr, &dst);
}

void MetroSvgIcons::destroy() {
    for (auto& kv : cache_) {
        if (kv.second) SDL_DestroyTexture(kv.second);
    }
    cache_.clear();
}

}  // namespace resona::ui::metro

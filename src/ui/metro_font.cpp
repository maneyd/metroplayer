#include "ui/metro_font.hpp"

#include <fontconfig/fontconfig.h>
#include <pango/pangocairo.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <unordered_map>

#include "i18n/i18n.hpp"

namespace resona::ui::metro {

namespace {

uint32_t nextUtf8(const std::string& text, size_t& index) {
    const unsigned char b0 = static_cast<unsigned char>(text[index]);
    if (b0 < 0x80) {
        ++index;
        return b0;
    }
    if ((b0 & 0xE0) == 0xC0 && index + 1 < text.size()) {
        const uint32_t cp = ((b0 & 0x1Fu) << 6) | (static_cast<unsigned char>(text[index + 1]) & 0x3Fu);
        index += 2;
        return cp;
    }
    if ((b0 & 0xF0) == 0xE0 && index + 2 < text.size()) {
        const uint32_t cp = ((b0 & 0x0Fu) << 12) |
                            ((static_cast<unsigned char>(text[index + 1]) & 0x3Fu) << 6) |
                            (static_cast<unsigned char>(text[index + 2]) & 0x3Fu);
        index += 3;
        return cp;
    }
    if ((b0 & 0xF8) == 0xF0 && index + 3 < text.size()) {
        const uint32_t cp = ((b0 & 0x07u) << 18) |
                            ((static_cast<unsigned char>(text[index + 1]) & 0x3Fu) << 12) |
                            ((static_cast<unsigned char>(text[index + 2]) & 0x3Fu) << 6) |
                            (static_cast<unsigned char>(text[index + 3]) & 0x3Fu);
        index += 4;
        return cp;
    }
    ++index;
    return '?';
}

std::string findFirstExisting(const std::vector<std::string>& paths) {
    for (const auto& p : paths) {
        std::ifstream f(p, std::ios::binary);
        if (f.good()) return p;
    }
    return {};
}

std::vector<std::string> bundledFontCandidates(const std::string& fileName) {
    std::vector<std::string> out;
    out.reserve(6);
    if (const char* dir = std::getenv("METRO_FONT_DIR"); dir != nullptr && *dir != '\0') {
        out.push_back((std::filesystem::path(dir) / fileName).string());
    }
    if (char* base = SDL_GetBasePath(); base != nullptr) {
        const std::filesystem::path exeDir(base);
        SDL_free(base);
        out.push_back((exeDir / "assets" / "fonts" / fileName).string());
        out.push_back((exeDir / ".." / "share" / "metroplayer" / "fonts" / fileName).string());
        out.push_back((exeDir / ".." / "assets" / "fonts" / fileName).string());
    }
#ifdef METRO_ASSET_DIR
    out.push_back((std::filesystem::path(METRO_ASSET_DIR) / "fonts" / fileName).string());
#endif
    return out;
}

std::string findFont(const std::string& bundledName, const std::vector<std::string>& systemPaths) {
    std::vector<std::string> candidates = bundledFontCandidates(bundledName);
    candidates.insert(candidates.end(), systemPaths.begin(), systemPaths.end());
    return findFirstExisting(candidates);
}

// Register bundled TTFs with fontconfig so Pango can select them by family.
void registerFont(const std::string& path) {
    if (path.empty()) return;
    FcConfigAppFontAddFile(FcConfigGetCurrent(), reinterpret_cast<const FcChar8*>(path.c_str()));
}

}  // namespace

struct MetroFont::Impl {
    SDL_Renderer* renderer = nullptr;
    PangoFontDescription* desc = nullptr;
    PangoContext* context = nullptr;
    PangoLayout* measure = nullptr;
    float size = 14.0f;
    float ascent = 11.0f;
    int lineHeight = 16;
    uint64_t epoch = 0;

    struct Tex {
        SDL_Texture* tex = nullptr;
        int w = 0;
        int h = 0;
    };
    mutable std::unordered_map<std::string, int> widths;
    mutable std::unordered_map<std::string, Tex> textures;

    void clearTextures() {
        for (auto& kv : textures) {
            if (kv.second.tex) SDL_DestroyTexture(kv.second.tex);
        }
        textures.clear();
    }

    // Drop caches when the active language changes.
    void syncEpoch() {
        const uint64_t current = i18n::epoch();
        if (current == epoch) return;
        epoch = current;
        widths.clear();
        clearTextures();
    }
};

MetroFont::MetroFont() = default;

MetroFont::~MetroFont() { destroy(); }

void MetroFont::destroy() {
    if (!impl_) return;
    impl_->clearTextures();
    if (impl_->measure) g_object_unref(impl_->measure);
    if (impl_->context) g_object_unref(impl_->context);
    if (impl_->desc) pango_font_description_free(impl_->desc);
    impl_.reset();
}

bool MetroFont::load(SDL_Renderer* renderer, const std::string& family, float pixelSize,
                     int weight, bool italic) {
    destroy();
    impl_ = std::make_unique<Impl>();
    impl_->renderer = renderer;
    impl_->size = pixelSize;

    impl_->desc = pango_font_description_new();
    pango_font_description_set_family(impl_->desc, family.c_str());
    pango_font_description_set_absolute_size(impl_->desc, pixelSize * PANGO_SCALE);
    pango_font_description_set_weight(impl_->desc, static_cast<PangoWeight>(weight));
    pango_font_description_set_style(impl_->desc, italic ? PANGO_STYLE_ITALIC : PANGO_STYLE_NORMAL);

    PangoFontMap* fontMap = pango_cairo_font_map_get_default();
    impl_->context = pango_font_map_create_context(fontMap);
    impl_->measure = pango_layout_new(impl_->context);
    pango_layout_set_font_description(impl_->measure, impl_->desc);

    if (PangoFontMetrics* metrics = pango_context_get_metrics(impl_->context, impl_->desc, nullptr)) {
        const double ascent = pango_font_metrics_get_ascent(metrics) / static_cast<double>(PANGO_SCALE);
        const double descent = pango_font_metrics_get_descent(metrics) / static_cast<double>(PANGO_SCALE);
        impl_->ascent = static_cast<float>(ascent);
        impl_->lineHeight = std::max(static_cast<int>(std::lround(ascent + descent)),
                                     static_cast<int>(std::lround(pixelSize * 1.15f)));
        pango_font_metrics_unref(metrics);
    } else {
        impl_->ascent = pixelSize * 0.8f;
        impl_->lineHeight = static_cast<int>(std::lround(pixelSize * 1.18f));
    }
    return true;
}

int MetroFont::height() const { return impl_ ? impl_->lineHeight : 0; }

int MetroFont::opticalCenterY(int boxY, int boxH, bool uppercase) const {
    if (!impl_) return boxY + boxH / 2;
    const float inkHeightCenter = impl_->ascent - (uppercase ? 0.36f : 0.28f) * impl_->size;
    return static_cast<int>(std::lround(static_cast<float>(boxY) + static_cast<float>(boxH) * 0.5f -
                                        inkHeightCenter));
}

int MetroFont::width(const std::string& text) const {
    if (!impl_ || !impl_->measure || text.empty()) return 0;
    impl_->syncEpoch();
    const std::string& translated = i18n::translate(text);
    const auto cached = impl_->widths.find(translated);
    if (cached != impl_->widths.end()) return cached->second;
    pango_layout_set_text(impl_->measure, translated.c_str(), static_cast<int>(translated.size()));
    int w = 0;
    int h = 0;
    pango_layout_get_pixel_size(impl_->measure, &w, &h);
    if (impl_->widths.size() > 4000) impl_->widths.clear();
    impl_->widths.emplace(translated, w);
    return w;
}

std::string MetroFont::fit(const std::string& text, int maxW) const {
    if (maxW <= 0) return {};
    const std::string translated = i18n::tr(text);
    if (width(translated) <= maxW) return translated;
    const int ellW = width("...");
    if (ellW >= maxW) return {};

    // Byte offsets at codepoint boundaries, so UTF-8 is never cut mid-sequence.
    std::vector<size_t> bounds;
    for (size_t i = 0; i < translated.size();) {
        bounds.push_back(i);
        nextUtf8(translated, i);
    }
    bounds.push_back(translated.size());

    size_t lo = 0;
    size_t hi = bounds.size() - 1;
    while (lo < hi) {
        const size_t mid = (lo + hi + 1) / 2;
        if (width(translated.substr(0, bounds[mid])) + ellW <= maxW) {
            lo = mid;
        } else {
            hi = mid - 1;
        }
    }
    return translated.substr(0, bounds[lo]) + "...";
}

std::vector<std::string> MetroFont::wrap(const std::string& text, int maxW, int maxLines) const {
    std::vector<std::string> result;
    if (text.empty() || maxW <= 0 || maxLines <= 0) return result;
    const std::string translated = i18n::tr(text);

    std::istringstream iss(translated);
    std::string word;
    std::string current;
    while (iss >> word) {
        std::string candidate = current.empty() ? word : (current + " " + word);
        if (width(candidate) <= maxW) {
            current = std::move(candidate);
        } else {
            if (!current.empty()) {
                result.push_back(std::move(current));
                current = word;
                if (static_cast<int>(result.size()) >= maxLines) break;
            } else {
                result.push_back(fit(word, maxW));
                current.clear();
                if (static_cast<int>(result.size()) >= maxLines) break;
            }
        }
    }
    if (!current.empty() && static_cast<int>(result.size()) < maxLines) {
        result.push_back(std::move(current));
    }
    if (static_cast<int>(result.size()) == maxLines) {
        std::string remaining;
        if (iss >> remaining) {
            result.back() = fit(result.back() + "...", maxW);
        } else {
            result.back() = fit(result.back(), maxW);
        }
    }
    return result;
}

void MetroFont::draw(SDL_Renderer* renderer, const std::string& text, int x, int y,
                     SDL_Color color) const {
    if (!impl_ || !impl_->context || text.empty() || color.a == 0) return;
    impl_->syncEpoch();
    const std::string& translated = i18n::translate(text);

    const auto cached = impl_->textures.find(translated);
    if (cached != impl_->textures.end()) {
        SDL_Texture* tex = cached->second.tex;
        SDL_SetTextureColorMod(tex, color.r, color.g, color.b);
        SDL_SetTextureAlphaMod(tex, color.a);
        SDL_Rect dst{x, y, cached->second.w, cached->second.h};
        SDL_RenderCopy(renderer, tex, nullptr, &dst);
        SDL_SetTextureColorMod(tex, 255, 255, 255);
        SDL_SetTextureAlphaMod(tex, 255);
        return;
    }

    PangoLayout* layout = pango_layout_new(impl_->context);
    pango_layout_set_font_description(layout, impl_->desc);
    pango_layout_set_text(layout, translated.c_str(), static_cast<int>(translated.size()));
    int w = 0;
    int h = 0;
    pango_layout_get_pixel_size(layout, &w, &h);
    if (w <= 0 || h <= 0) {
        g_object_unref(layout);
        return;
    }

    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    cairo_t* cr = cairo_create(surface);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 1.0);
    pango_cairo_update_layout(cr, layout);
    pango_cairo_show_layout(cr, layout);
    cairo_destroy(cr);
    cairo_surface_flush(surface);

    // Cairo stores premultiplied alpha; turn the run into straight white + alpha
    // so SDL color modulation tints it correctly.
    unsigned char* data = cairo_image_surface_get_data(surface);
    const int stride = cairo_image_surface_get_stride(surface);
    for (int row = 0; row < h; ++row) {
        auto* pixels = reinterpret_cast<uint32_t*>(data + row * stride);
        for (int col = 0; col < w; ++col) {
            const uint32_t alpha = pixels[col] >> 24;
            pixels[col] = alpha ? (alpha << 24) | 0x00FFFFFFu : 0;
        }
    }
    cairo_surface_mark_dirty(surface);

    SDL_Texture* texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888,
                                             SDL_TEXTUREACCESS_STATIC, w, h);
    if (texture) {
        SDL_UpdateTexture(texture, nullptr, data, stride);
        SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
    }
    cairo_surface_destroy(surface);
    g_object_unref(layout);
    if (!texture) return;

    if (impl_->textures.size() > 600) impl_->clearTextures();
    impl_->textures.emplace(translated, Impl::Tex{texture, w, h});

    SDL_SetTextureColorMod(texture, color.r, color.g, color.b);
    SDL_SetTextureAlphaMod(texture, color.a);
    SDL_Rect dst{x, y, w, h};
    SDL_RenderCopy(renderer, texture, nullptr, &dst);
    SDL_SetTextureColorMod(texture, 255, 255, 255);
    SDL_SetTextureAlphaMod(texture, 255);
}

bool MetroFonts::load(SDL_Renderer* renderer) {
    const std::string light = findFont("OpenSans-Light.ttf", {
        "/usr/share/fonts/truetype/open-sans/OpenSans-Light.ttf",
        "/usr/share/fonts/opentype/cantarell/Cantarell-VF.otf",
        "/usr/share/fonts/truetype/ubuntu/Ubuntu-L.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-ExtraLight.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    });
    const std::string regular = findFont("OpenSans-Regular.ttf", {
        "/usr/share/fonts/truetype/open-sans/OpenSans-Regular.ttf",
        "/usr/share/fonts/opentype/cantarell/Cantarell-VF.otf",
        "/usr/share/fonts/truetype/ubuntu/Ubuntu-R.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
    });
    const std::string semibold = findFont("OpenSans-Semibold.ttf", {
        "/usr/share/fonts/truetype/open-sans/OpenSans-Semibold.ttf",
        "/usr/share/fonts/opentype/cantarell/Cantarell-VF.otf",
        "/usr/share/fonts/truetype/ubuntu/Ubuntu-M.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
    });
    const std::string bold = findFont("OpenSans-Bold.ttf", {
        "/usr/share/fonts/truetype/open-sans/OpenSans-Bold.ttf",
        "/usr/share/fonts/opentype/cantarell/Cantarell-VF.otf",
        "/usr/share/fonts/truetype/ubuntu/Ubuntu-B.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf",
    });

    if (light.empty() && regular.empty() && semibold.empty() && bold.empty()) return false;

    for (const std::string* path : {&light, &regular, &semibold, &bold}) registerFont(*path);

    // Fontconfig falls back to whatever covers the script; prefer Open Sans
    // with crisp system fallbacks for broad Unicode coverage.
    const std::string family = "Open Sans, Cantarell, Ubuntu, Noto Sans, DejaVu Sans, FreeSans, Liberation Sans";

    constexpr int kLight = 300;
    constexpr int kNormal = 400;
    constexpr int kSemi = 600;
    constexpr int kBold = 700;

    bool ok = true;
    ok &= header46.load(renderer, family, 38.0f, kLight);
    ok &= header42.load(renderer, family, 34.0f, kLight);
    ok &= header40.load(renderer, family, 32.0f, kLight);
    ok &= header34.load(renderer, family, 28.0f, kLight);
    ok &= title30.load(renderer, family, 26.0f, kLight);
    ok &= tab28.load(renderer, family, 24.0f, kLight);
    ok &= blade24.load(renderer, family, 21.0f, kLight);
    ok &= lyricActive24.load(renderer, family, 22.0f, kSemi);
    ok &= lyricInactive20.load(renderer, family, 18.0f, kLight);
    ok &= hero21.load(renderer, family, 20.0f, kSemi);
    ok &= tile19.load(renderer, family, 19.0f, kSemi);
    ok &= body17.load(renderer, family, 16.0f, kNormal);
    ok &= bold15.load(renderer, family, 15.0f, kSemi);
    ok &= semi14.load(renderer, family, 14.0f, kSemi);
    ok &= reg14.load(renderer, family, 14.0f, kNormal);
    ok &= light13.load(renderer, family, 13.0f, kNormal);
    ok &= semi11.load(renderer, family, 12.0f, kSemi);
    ok &= bold9.load(renderer, family, 10.0f, kBold);
    return ok;
}

void MetroFonts::destroy() {
    header46.destroy();
    header42.destroy();
    header40.destroy();
    header34.destroy();
    title30.destroy();
    tab28.destroy();
    blade24.destroy();
    lyricActive24.destroy();
    lyricInactive20.destroy();
    hero21.destroy();
    tile19.destroy();
    body17.destroy();
    bold15.destroy();
    semi14.destroy();
    reg14.destroy();
    light13.destroy();
    semi11.destroy();
    bold9.destroy();
}

}  // namespace resona::ui::metro

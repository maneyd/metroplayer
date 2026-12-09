#pragma once

#include <SDL.h>

#include <string>
#include <unordered_map>
#include <vector>

namespace resona::ui::metro {

class MetroSvgIcons {
public:
    bool load(SDL_Renderer* renderer);
    void draw(SDL_Renderer* renderer, const std::string& name, SDL_Rect dst, SDL_Color color);
    void destroy();

private:
    struct Point {
        float x = 0.0f;
        float y = 0.0f;
    };

    struct Subpath {
        std::vector<Point> pts;
        bool closed = false;
    };

    struct Shape {
        enum class Kind { Circle, Rect, Path };
        Kind kind = Kind::Path;
        bool hasFill = false;
        bool hasStroke = false;
        float strokeWidth = 2.0f;

        float cx = 0.0f;
        float cy = 0.0f;
        float r = 0.0f;

        float rx = 0.0f;
        float ry = 0.0f;
        float rw = 0.0f;
        float rh = 0.0f;

        std::vector<Subpath> subpaths;
        float minX = 0.0f;
        float minY = 0.0f;
        float maxX = 0.0f;
        float maxY = 0.0f;
    };

    struct Document {
        float vx = 0.0f;
        float vy = 0.0f;
        float vw = 24.0f;
        float vh = 24.0f;
        std::vector<Shape> shapes;
    };

    std::unordered_map<std::string, Document> docs_;
    std::unordered_map<std::string, SDL_Texture*> cache_;

    bool loadIconFile(const std::string& name);
    SDL_Texture* getOrRasterize(SDL_Renderer* renderer, const std::string& name, int w, int h);
};

}  // namespace resona::ui::metro

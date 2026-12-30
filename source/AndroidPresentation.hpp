#pragma once

#include <SDL.h>
#include <SDL_opengles2.h>
#include <array>
#include <cstdint>
#include <map>
#include <utility>
#include "Constants.hpp"
#include "Emulation/Controller.hpp"

// Android draws the game and the overlay independently in physical screen pixels.
class AndroidPresentation {
public:
    struct Rect { float x, y, w, h; };
    enum Control { Dpad, B, A, Select, Start, Menu, Count };
    static std::array<Rect, Count> layout(int width, int height);
    static Rect gameViewport(int width, int height);

    bool initialize(SDL_Window* window, bool vsync);
    void shutdown();
    void render(const uint32_t* pixels);
    void handleEvent(const SDL_Event& event, Controller& controller);
    void releaseAll(Controller& controller);
    bool isButtonDown(ControllerButton button) const;
    bool takeMenuRequest();
    void setCrtEnabled(bool enabled) { crtEnabled = enabled; }
    bool isCrtEnabled() const { return crtEnabled; }

private:
    struct Image { GLuint texture = 0; int width = 0, height = 0; };
    SDL_Window* window = nullptr;
    SDL_GLContext context = nullptr;
    GLuint crtProgram = 0, overlayProgram = 0, gameTexture = 0;
    std::array<Image, Count> images{};
    std::array<uint8_t, RENDER_WIDTH * RENDER_HEIGHT * 4> rgba{};
    std::map<std::pair<SDL_TouchID,SDL_FingerID>,uint8_t> fingers;
    uint8_t down = 0;
    bool menuRequested = false;
    bool crtEnabled = true;

    bool loadGraphics();
    void destroyGraphics();
    void updateTouchState(Controller& controller);
    uint8_t hit(float x, float y, const std::array<Rect, Count>& rects) const;
    void draw(GLuint program, GLuint texture, const Rect& rect, int w, int h, float opacity);
};

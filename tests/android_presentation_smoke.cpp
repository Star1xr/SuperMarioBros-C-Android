// Host GLES2 smoke test: no ROM, no engine, no game/audio code is executed.
// See tests/run-android-presentation-smoke.sh.
#include "AndroidPresentation.hpp"
#include "AndroidRomValidation.hpp"
#include <cassert>
#include <cmath>
#include <iostream>
#include <fstream>
#include <vector>
static unsigned vibrations=0;
void androidVibrate(int) { ++vibrations; }

int main(int argc,char** argv) {
    assert(SDL_Init(SDL_INIT_VIDEO)==0);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION,2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION,0);
    auto* window=SDL_CreateWindow("Smoke",0,0,1600,900,SDL_WINDOW_OPENGL|SDL_WINDOW_HIDDEN);
    if(!window) {std::cerr<<SDL_GetError()<<'\n';return 1;}
    AndroidPresentation p;
    assert(p.initialize(window,false));
    int w,h; SDL_GL_GetDrawableSize(window,&w,&h);
    assert(w==1600&&h==900);
    auto g=AndroidPresentation::gameViewport(w,h);
    assert(g.x==200&&g.y==0&&g.w==1200&&g.h==900);
    auto narrow=AndroidPresentation::gameViewport(1000,900);
    assert(narrow.x==0&&narrow.w==1000&&narrow.h==750&&narrow.y==75);
    auto layout=AndroidPresentation::layout(w,h);
    assert(std::abs(layout[AndroidPresentation::Dpad].x+layout[AndroidPresentation::Dpad].w/2-188)<.01);
    assert(std::abs(layout[AndroidPresentation::Select].x+layout[AndroidPresentation::Select].w/2-687)<.01);
    Controller controller;
    auto event=[&](Uint32 type,Sint64 finger,float x,float y,Sint64 touch=1) {
        SDL_Event e{};e.type=type;e.tfinger.touchId=touch;e.tfinger.fingerId=finger;
        e.tfinger.x=x/w;e.tfinger.y=y/h;p.handleEvent(e,controller);
    };
    // Same residue modulo 16 previously collided. IDs are now tracked in full.
    event(SDL_FINGERDOWN,1,135,650);
    assert(p.isButtonDown(BUTTON_LEFT)&&p.isButtonDown(BUTTON_UP));
    event(SDL_FINGERDOWN,17,1340,735);
    event(SDL_FINGERDOWN,-17,1470,688);
    assert(p.isButtonDown(BUTTON_A)&&p.isButtonDown(BUTTON_B)&&p.isButtonDown(BUTTON_LEFT));
    // Two fingers on B; releasing either must not release the other.
    event(SDL_FINGERDOWN,17,1340,735,2);
    event(SDL_FINGERUP,17,1340,735);
    assert(p.isButtonDown(BUTTON_B));
    event(SDL_FINGERUP,17,1340,735,2);
    assert(!p.isButtonDown(BUTTON_B));
    event(SDL_FINGERMOTION,1,188,697);
    assert(!p.isButtonDown(BUTTON_LEFT)&&!p.isButtonDown(BUTTON_UP));
    event(SDL_FINGERDOWN,19,913,810);
    assert(p.isButtonDown(BUTTON_START));
    event(SDL_FINGERDOWN,20,1496,74);
    assert(p.takeMenuRequest()&&!p.isButtonDown(BUTTON_START)&&!p.isButtonDown(BUTTON_A));
    event(SDL_FINGERMOTION,19,913,810);
    assert(!p.isButtonDown(BUTTON_START)); // stale motion after menu/background
    assert(vibrations>=5);
    p.releaseAll(controller);
    // Original artwork has alpha at edges; ensure SDL BMP decoder preserves it.
    SDL_Surface* bmp=SDL_LoadBMP("android-controls/dpad.bmp");
    assert(bmp);
    auto* surf=SDL_ConvertSurfaceFormat(bmp,SDL_PIXELFORMAT_RGBA32,0);
    SDL_FreeSurface(bmp);assert(surf);
    auto* pixels=static_cast<uint8_t*>(surf->pixels);
    assert(pixels[3]==0);
    bool opaque=false;for(int y=0;y<surf->h;++y)for(int x=0;x<surf->w;++x)opaque|=pixels[y*surf->pitch+x*4+3]>200;
    assert(opaque);SDL_FreeSurface(surf);
    std::vector<uint32_t> frame(RENDER_WIDTH*RENDER_HEIGHT);
    for(int y=0;y<RENDER_HEIGHT;++y)for(int x=0;x<RENDER_WIDTH;++x)
        frame[y*RENDER_WIDTH+x]=0xff000000u|(uint32_t(x)<<16)|(uint32_t(239-y)<<8)|0x50u;
    p.render(frame.data());
    assert(glGetError()==GL_NO_ERROR);
    uint8_t crt[4]{}, stock[4]{};
    glReadPixels(800,450,1,1,GL_RGBA,GL_UNSIGNED_BYTE,crt);
    p.setCrtEnabled(false);
    assert(!p.isCrtEnabled());
    p.render(frame.data());
    glReadPixels(800,450,1,1,GL_RGBA,GL_UNSIGNED_BYTE,stock);
    assert(glGetError()==GL_NO_ERROR);
    assert(stock[0]>=127 && stock[0]<=128 && stock[1]>=119 && stock[1]<=120 && stock[2]==0x50);
    assert(crt[0]!=stock[0] || crt[1]!=stock[1]);
    p.setCrtEnabled(true);
    p.render(frame.data());
    assert(p.isCrtEnabled());
    // Synthetic headers only. No game data and no protected audio are needed.
    std::vector<uint8_t> fakeRom(AndroidRomValidation::Size);
    fakeRom[0]='N';fakeRom[1]='E';fakeRom[2]='S';fakeRom[3]=0x1a;fakeRom[4]=2;fakeRom[5]=1;
    assert(AndroidRomValidation::validHeader(fakeRom.data(),fakeRom.size()));
    assert(!AndroidRomValidation::validRom(fakeRom.data(),fakeRom.size()));
    fakeRom[6]=4; // unsupported trainer shifts payload
    assert(!AndroidRomValidation::validHeader(fakeRom.data(),fakeRom.size()));
    assert(!AndroidRomValidation::validHeader(fakeRom.data(),fakeRom.size()-1));
    const uint8_t known[]={'1','2','3','4','5','6','7','8','9'};
    assert(AndroidRomValidation::payloadCrc(known,sizeof(known))==0xcbf43926u);
    if(argc>1) {
        std::vector<uint8_t> rgba(w*h*4);
        glReadPixels(0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,rgba.data());
        std::ofstream out(argv[1],std::ios::binary);
        out.write(reinterpret_cast<const char*>(rgba.data()),rgba.size());
    }
    p.shutdown();SDL_DestroyWindow(window);SDL_Quit();
    std::cout<<"GLES2 render, asset alpha, viewport and full-ID multi-touch smoke passed\n";
}

#include "AndroidPresentation.hpp"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace {
constexpr uint8_t bit(ControllerButton button) { return uint8_t(1u << unsigned(button)); }
bool inside(float x,float y,const AndroidPresentation::Rect& r) {
    return x >= r.x && x <= r.x+r.w && y >= r.y && y <= r.y+r.h;
}

std::string readAsset(const char* name) {
    // SDL_RWFromFile reads Android APK assets as well as ordinary host files.
    SDL_RWops* file = SDL_RWFromFile(name, "rb");
    if (!file) return {};
    Sint64 size = SDL_RWsize(file);
    std::string result;
    if (size > 0 && size < 128 * 1024) {
        result.resize(static_cast<size_t>(size));
        if (SDL_RWread(file,result.data(),1,result.size()) != result.size()) result.clear();
    }
    SDL_RWclose(file);
    return result;
}

GLuint compile(GLenum type,const std::string& text) {
    GLuint shader=glCreateShader(type);
    const char* source=text.c_str();
    glShaderSource(shader,1,&source,nullptr);
    glCompileShader(shader);
    GLint ok=0; glGetShaderiv(shader,GL_COMPILE_STATUS,&ok);
    if (!ok) {
        char log[2048]{}; glGetShaderInfoLog(shader,sizeof(log),nullptr,log);
        SDL_Log("Android shader compilation failed: %s",log);
        glDeleteShader(shader); return 0;
    }
    return shader;
}

GLuint link(const std::string& vertex,const std::string& fragment) {
    GLuint vs=compile(GL_VERTEX_SHADER,vertex), fs=compile(GL_FRAGMENT_SHADER,fragment);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return 0;
    }
    GLuint program=glCreateProgram();
    glAttachShader(program,vs); glAttachShader(program,fs); glLinkProgram(program);
    glDeleteShader(vs); glDeleteShader(fs);
    GLint ok=0; glGetProgramiv(program,GL_LINK_STATUS,&ok);
    if (!ok) {
        char log[2048]{}; glGetProgramInfoLog(program,sizeof(log),nullptr,log);
        SDL_Log("Android shader link failed: %s",log);
        glDeleteProgram(program);return 0;
    }
    return program;
}

GLuint makeTexture(int w,int h,const void* pixels,GLint filter) {
    GLuint texture=0;glGenTextures(1,&texture);glBindTexture(GL_TEXTURE_2D,texture);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,filter);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,filter);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT,1);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
    return texture;
}
constexpr char overlayVS[] = R"(#version 100
attribute vec4 VertexCoord;
attribute vec2 TexCoord;
varying vec2 uv;
void main(){gl_Position=VertexCoord;uv=TexCoord;}
)";
constexpr char overlayFS[] = R"(#version 100
precision mediump float;
uniform sampler2D Texture;
uniform float Opacity;
varying vec2 uv;
void main(){vec4 color=texture2D(Texture,uv);gl_FragColor=vec4(color.rgb,color.a*Opacity);}
)";
}

std::array<AndroidPresentation::Rect, AndroidPresentation::Count> AndroidPresentation::layout(int width,int height) {
    // Preserve the approved 1600x900 composition, anchor to screen edges,
    // shrink on narrower aspect ratios, and never stretch the source artwork.
    float w=float(width),h=float(height),s=std::min(w/1600.f,h/900.f);
    auto rect=[s](float cx,float cy,float sourceWidth,float ratio) {
        float ww=sourceWidth*s,hh=std::round(ww*ratio);
        return Rect{cx-ww/2,cy-hh/2,ww,hh};
    };
    return {
        rect(188*s,h-203*s,242,142.f/145.f),
        rect(w-260*s,h-165*s,122,67.f/66.f),
        rect(w-130*s,h-212*s,122,67.f/66.f),
        rect(w/2-113*s,h-90*s,132,48.f/102.f),
        rect(w/2+113*s,h-90*s,132,48.f/100.f),
        rect(w-104*s,74*s,80,1.f)
    };
}

AndroidPresentation::Rect AndroidPresentation::gameViewport(int width,int height) {
    int w=std::min(width,height*4/3),h=std::min(height,width*3/4);
    return {float((width-w)/2),float((height-h)/2),float(w),float(h)};
}

bool AndroidPresentation::initialize(SDL_Window* target,bool vsync) {
    window=target;
    context=SDL_GL_CreateContext(window);
    if (!context) { SDL_Log("GLES2 context: %s",SDL_GetError());return false; }
    SDL_GL_SetSwapInterval(vsync?1:0);
    return loadGraphics();
}

bool AndroidPresentation::loadGraphics() {
    const auto shader=readAsset("crt-pi.glsl");
    if (!shader.empty()) {
        crtProgram=link("#version 100\n#define VERTEX\n"+shader,"#version 100\n#define FRAGMENT\n"+shader);
    }
    overlayProgram=link(overlayVS,overlayFS);
    if (!overlayProgram) { destroyGraphics(); return false; }
    // A driver that cannot compile the upstream shader still gets a correct,
    // unfiltered game image and functioning controls rather than a black screen.
    if (!crtProgram) SDL_Log("CRT shader unavailable; using unfiltered output");
    gameTexture=makeTexture(RENDER_WIDTH,RENDER_HEIGHT,nullptr,GL_LINEAR);
    if (!gameTexture) { destroyGraphics(); return false; }
    static constexpr const char* names[]={"dpad","b","a","select-labeled","start-labeled","menu"};
    for (unsigned i=0;i<Count;++i) {
        std::string path="android-controls/"+std::string(names[i])+".bmp";
        SDL_Surface* decoded=SDL_LoadBMP(path.c_str());
        if (!decoded) { SDL_Log("Cannot read %s: %s",path.c_str(),SDL_GetError());destroyGraphics();return false; }
        SDL_Surface* surface=SDL_ConvertSurfaceFormat(decoded,SDL_PIXELFORMAT_RGBA32,0);
        SDL_FreeSurface(decoded);
        if (!surface) { destroyGraphics(); return false; }
        const size_t row=static_cast<size_t>(surface->w)*4;
        const void* data=surface->pixels;
        std::vector<uint8_t> packed;
        if (size_t(surface->pitch)!=row) {
            packed.resize(row*surface->h);
            for (int y=0;y<surface->h;++y)
                std::copy_n(static_cast<uint8_t*>(surface->pixels)+y*surface->pitch,row,packed.data()+y*row);
            data=packed.data();
        }
        images[i]={makeTexture(surface->w,surface->h,data,GL_LINEAR),surface->w,surface->h};
        SDL_FreeSurface(surface);
        if (!images[i].texture) { destroyGraphics(); return false; }
    }
    return true;
}

void AndroidPresentation::destroyGraphics() {
    for(auto& img:images) { if(img.texture) glDeleteTextures(1,&img.texture);img={}; }
    if(gameTexture) glDeleteTextures(1,&gameTexture);
    if(crtProgram) glDeleteProgram(crtProgram);
    if(overlayProgram) glDeleteProgram(overlayProgram);
    gameTexture=crtProgram=overlayProgram=0;
}

void AndroidPresentation::shutdown() {
    if(context) {
        if (SDL_GL_MakeCurrent(window,context)==0) destroyGraphics();
        SDL_GL_DeleteContext(context); context=nullptr;
    }
}

void AndroidPresentation::draw(GLuint program,GLuint texture,const Rect& r,int w,int h,float opacity) {
    const GLfloat left=2*r.x/w-1, right=2*(r.x+r.w)/w-1;
    const GLfloat top=1-2*r.y/h, bottom=1-2*(r.y+r.h)/h;
    const GLfloat vertices[]={left,bottom,0,1,right,bottom,0,1,left,top,0,1,right,top,0,1};
    // Rows in both the NES framebuffer and SDL decoded textures start at the top.
    const GLfloat uv[]={0,1,1,1,0,0,1,0};
    glUseProgram(program);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D,texture);
    glUniform1i(glGetUniformLocation(program,"Texture"),0);
    glUniform1f(glGetUniformLocation(program,"Opacity"),opacity);
    GLint pos=glGetAttribLocation(program,"VertexCoord"),tex=glGetAttribLocation(program,"TexCoord");
    glBindBuffer(GL_ARRAY_BUFFER,0);
    if(pos>=0) { glEnableVertexAttribArray(pos);glVertexAttribPointer(pos,4,GL_FLOAT,GL_FALSE,0,vertices); }
    if(tex>=0) { glEnableVertexAttribArray(tex);glVertexAttribPointer(tex,2,GL_FLOAT,GL_FALSE,0,uv); }
    glDrawArrays(GL_TRIANGLE_STRIP,0,4);
    if(pos>=0) glDisableVertexAttribArray(pos);
    if(tex>=0) glDisableVertexAttribArray(tex);
}

void AndroidPresentation::render(const uint32_t* pixels) {
    if(!context || SDL_GL_MakeCurrent(window,context)!=0) return;
    // EGL can recreate a context while an activity is backgrounded. Rebuild GPU
    // objects if the driver no longer recognises the prior program.
    if(!glIsProgram(overlayProgram)) {
        crtProgram=overlayProgram=gameTexture=0; images={};
        if(!loadGraphics()) return;
    }
    int w=0,h=0;SDL_GL_GetDrawableSize(window,&w,&h);
    if(w<=0 || h<=0)return;
    for(size_t i=0;i<RENDER_WIDTH*RENDER_HEIGHT;++i) {
        uint32_t c=pixels[i];rgba[4*i]=uint8_t(c>>16);rgba[4*i+1]=uint8_t(c>>8);
        rgba[4*i+2]=uint8_t(c);rgba[4*i+3]=255;
    }
    glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,gameTexture);
    glTexSubImage2D(GL_TEXTURE_2D,0,0,0,RENDER_WIDTH,RENDER_HEIGHT,GL_RGBA,GL_UNSIGNED_BYTE,rgba.data());
    glDisable(GL_DEPTH_TEST);glDisable(GL_SCISSOR_TEST);glDisable(GL_BLEND);
    glViewport(0,0,w,h);glClearColor(.071f,.075f,.079f,1.f);glClear(GL_COLOR_BUFFER_BIT);
    Rect vp=gameViewport(w,h);
    if(vp.w<=0 || vp.h<=0)return;
    glViewport(int(vp.x),h-int(vp.y+vp.h),int(vp.w),int(vp.h));
    const bool useCrt=crtEnabled && crtProgram!=0;
    glBindTexture(GL_TEXTURE_2D,gameTexture);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,useCrt?GL_LINEAR:GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,useCrt?GL_LINEAR:GL_NEAREST);
    GLuint program=useCrt?crtProgram:overlayProgram;
    if(useCrt) {
        glUseProgram(crtProgram);
        static constexpr GLfloat identity[]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
        glUniformMatrix4fv(glGetUniformLocation(crtProgram,"MVPMatrix"),1,GL_FALSE,identity);
        glUniform2f(glGetUniformLocation(crtProgram,"TextureSize"),RENDER_WIDTH,RENDER_HEIGHT);
        glUniform2f(glGetUniformLocation(crtProgram,"InputSize"),RENDER_WIDTH,RENDER_HEIGHT);
        glUniform2f(glGetUniformLocation(crtProgram,"OutputSize"),vp.w,vp.h);
    }
    draw(program,gameTexture,{0,0,vp.w,vp.h},int(vp.w),int(vp.h),1.f);
    // Full-screen, high-resolution overlay goes AFTER the CRT pass, never through it.
    glViewport(0,0,w,h);glEnable(GL_BLEND);glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    auto controls=layout(w,h);
    for(unsigned i=0;i<Count;++i) {
        float opacity=i<=A?.88f:1.f;
        bool pressed=(i==Dpad && (down & (bit(BUTTON_UP)|bit(BUTTON_DOWN)|bit(BUTTON_LEFT)|bit(BUTTON_RIGHT))))
            || (i==A && isButtonDown(BUTTON_A)) || (i==B && isButtonDown(BUTTON_B));
        if(pressed) opacity=1.f;
        draw(overlayProgram,images[i].texture,controls[i],w,h,opacity);
    }
    glDisable(GL_BLEND);
    SDL_GL_SwapWindow(window);
}

uint8_t AndroidPresentation::hit(float x,float y,const std::array<Rect,Count>& rs) const {
    if(inside(x,y,rs[Dpad])) {
        const Rect& r=rs[Dpad];
        float dx=(x-r.x-r.w/2)/(r.w/2),dy=(y-r.y-r.h/2)/(r.h/2);
        uint8_t state=0;
        // Independent axes give diagonals with a neutral centre.
        if(dx<-.24f)state|=bit(BUTTON_LEFT);else if(dx>.24f)state|=bit(BUTTON_RIGHT);
        if(dy<-.24f)state|=bit(BUTTON_UP);else if(dy>.24f)state|=bit(BUTTON_DOWN);
        return state;
    }
    if(inside(x,y,rs[A]))return bit(BUTTON_A);
    if(inside(x,y,rs[B]))return bit(BUTTON_B);
    if(inside(x,y,rs[Select]))return bit(BUTTON_SELECT);
    if(inside(x,y,rs[Start]))return bit(BUTTON_START);
    return 0;
}

void AndroidPresentation::updateTouchState(Controller& controller) {
    uint8_t merged=0;
    for(const auto& finger:fingers)merged|=finger.second;
    if(merged & ~down) { extern void androidVibrate(int);androidVibrate(15); }
    for(unsigned i=0;i<8;++i) {
        uint8_t mask=uint8_t(1u<<i);
        if((down&mask)!=(merged&mask))controller.setButtonState(ControllerButton(i),(merged&mask)!=0);
    }
    down=merged;
}

void AndroidPresentation::handleEvent(const SDL_Event& event,Controller& controller) {
    if(event.type!=SDL_FINGERDOWN && event.type!=SDL_FINGERMOTION && event.type!=SDL_FINGERUP)return;
    auto id=std::make_pair(event.tfinger.touchId,event.tfinger.fingerId);
    if(event.type==SDL_FINGERUP) {
        fingers.erase(id);updateTouchState(controller);return;
    }
    int w=0,h=0;SDL_GL_GetDrawableSize(window,&w,&h);
    if(w<=0 || h<=0)return;
    float x=event.tfinger.x*w,y=event.tfinger.y*h;
    auto rs=layout(w,h);
    if(event.type==SDL_FINGERDOWN && inside(x,y,rs[Menu])) {
        menuRequested=true;releaseAll(controller);
        extern void androidVibrate(int);androidVibrate(15);
        return;
    }
    if(event.type==SDL_FINGERDOWN) {
        if(fingers.size()>=32) return;
        fingers[id]=hit(x,y,rs);
    } else if(auto it=fingers.find(id);it!=fingers.end()) {
        it->second=hit(x,y,rs);
    }
    updateTouchState(controller);
}

void AndroidPresentation::releaseAll(Controller& controller) {
    fingers.clear();updateTouchState(controller);
}
bool AndroidPresentation::isButtonDown(ControllerButton button) const {return (down&bit(button))!=0;}
bool AndroidPresentation::takeMenuRequest() {bool result=menuRequested;menuRequested=false;return result;}

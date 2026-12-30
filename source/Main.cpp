#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <fstream>
#include <streambuf>
#include <array>
#include <cstdint>

#include <SDL.h>

#ifdef __ANDROID__
#include <jni.h>
#include <SDL_system.h>
#endif

#include "Emulation/Controller.hpp"
#include "SMB/SMBEngine.hpp"
#include "Util/Video.hpp"

#include "Configuration.hpp"
#include "Constants.hpp"
#include "OpenGLRendering.hpp"
#ifdef __ANDROID__
#include "AndroidPresentation.hpp"
#include "AndroidRomValidation.hpp"
#else
#include "TouchControls.hpp"
#endif

uint8_t* romImage;
static SDL_Window* window;
#ifndef __ANDROID__
static SDL_Renderer* renderer;
static SDL_Texture* texture;
static SDL_Texture* scanlineTexture;
#endif
static SDL_GameController* gameController;
static SMBEngine* smbEngine = nullptr;
static bool audioOpened = false;
static int audioCallbackSamples = 2048;

static int audioWarmupFrameCount()
{
    if (!audioOpened) return 0;
    const int frequency = Configuration::getAudioFrequency();
    const int frameRate = Configuration::getFrameRate();
    if (frequency <= 0 || frameRate <= 0) return 1;
    return static_cast<int>((static_cast<int64_t>(audioCallbackSamples) * frameRate + frequency - 1) / frequency) + 1;
}
#ifdef __ANDROID__
static AndroidPresentation* touchControls = nullptr;
#else
static TouchControls* touchControls = nullptr;
#endif
static uint32_t renderBuffer[RENDER_WIDTH * RENDER_HEIGHT];

/// <summary>
/// Smallest valid ROM image: 16 byte iNES header + 32 KiB PRG + 8 KiB CHR. The engine reads CHR data at
/// offset 16 + 2 * 16384, so a shorter file would be read out of bounds.
/// </summary>
static constexpr Sint64 MIN_ROM_IMAGE_SIZE = 16 + 2 * 16384 + 8192;

#ifdef __ANDROID__
// SDL's Activity is the only bridge needed by the native startup/menu code.
// Release JNI local references and clear lookup/call exceptions on every path.
class AndroidActivityCall {
public:
    JNIEnv* env = static_cast<JNIEnv*>(SDL_AndroidGetJNIEnv());
    jobject activity = env ? static_cast<jobject>(SDL_AndroidGetActivity()) : nullptr;
    jclass clazz = activity ? env->GetObjectClass(activity) : nullptr;
    ~AndroidActivityCall() {
        if (!env) return;
        if (env->ExceptionCheck()) env->ExceptionClear();
        if (clazz) env->DeleteLocalRef(clazz);
        if (activity) env->DeleteLocalRef(activity);
    }
    jmethodID method(const char* name,const char* signature) const {
        return clazz ? env->GetMethodID(clazz,name,signature) : nullptr;
    }
};

static std::string selectedAndroidRomPath() {
    AndroidActivityCall call;
    auto method=call.method("getSelectedRomPath","()Ljava/lang/String;");
    if(!method) return {};
    auto result=static_cast<jstring>(call.env->CallObjectMethod(call.activity,method));
    if (!result || call.env->ExceptionCheck()) return {};
    const char* chars=call.env->GetStringUTFChars(result,nullptr);
    std::string path=chars?chars:"";
    if(chars) call.env->ReleaseStringUTFChars(result,chars);
    call.env->DeleteLocalRef(result);
    return path;
}

static bool androidBoolean(const char* name,bool fallback) {
    AndroidActivityCall call;
    auto method=call.method(name,"()Z");
    if(!method) return fallback;
    bool result=call.env->CallBooleanMethod(call.activity,method)!=JNI_FALSE;
    return call.env->ExceptionCheck()?fallback:result;
}
static int androidPickerState() {
    AndroidActivityCall call;
    auto method=call.method("pollRomPicker","()I");
    if(!method) return 4;
    int result=call.env->CallIntMethod(call.activity,method);
    return call.env->ExceptionCheck()?4:result;
}
static void saveAndroidCrt(bool enabled) {
    AndroidActivityCall call;
    auto method=call.method("setCrtEnabled","(Z)V");
    if(method) call.env->CallVoidMethod(call.activity,method,jboolean(enabled));
}
#endif

/// <summary>
/// Open the configured ROM file. On Android the ROM is not bundled with the app: it is looked up in the app's
/// external and internal storage directories first, then through SDL's default lookup (APK assets or a literal path).
/// </summary>
static SDL_RWops* openRomFile(bool& imported)
{
	imported = false;
	const std::string& name = Configuration::getRomFileName();
#ifdef __ANDROID__
    const auto selected=selectedAndroidRomPath();
    if (!selected.empty()) {
        SDL_RWops* file=SDL_RWFromFile(selected.c_str(),"rb");
        if (file) { imported=true; return file; }
    }
	if (!name.empty() && name[0] != '/')
	{
		const char* directories[] = { SDL_AndroidGetExternalStoragePath(), SDL_AndroidGetInternalStoragePath() };
		for (const char* directory : directories)
		{
			if (directory == nullptr)
			{
				continue;
			}
			SDL_RWops* file = SDL_RWFromFile((std::string(directory) + "/" + name).c_str(), "rb");
			if (file != nullptr)
			{
				return file;
			}
		}
	}
#endif
	return SDL_RWFromFile(name.c_str(), "rb");
}

/// <summary>
/// Report a ROM loading problem. On Android there is no console, so log it and show a dialog that says where the
/// ROM file has to be placed.
/// </summary>
static void reportRomError(const std::string& message)
{
	std::cout << message << "\n";
#ifdef __ANDROID__
	SDL_Log("%s", message.c_str());
	const char* externalPath = SDL_AndroidGetExternalStoragePath();
	std::string text = message + "\n\nCopy your own, unmodified ROM file named\n\"" + Configuration::getRomFileName()
		+ "\"\ninto this folder and start the app again:\n" + (externalPath != nullptr ? externalPath : "(app storage is unavailable)");
	SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, APP_TITLE, text.c_str(), nullptr);
#endif
}

/// <summary>
/// Load the Super Mario Bros. ROM image.
/// </summary>
/// <returns>true if the file was loaded successfully.</returns>
static bool loadRomImage(bool* missing = nullptr)
{
    if (missing) *missing=false;
    bool imported=false;
	SDL_RWops* file = openRomFile(imported);
	if (file == nullptr)
	{
        if (missing) *missing=true;
        else reportRomError("Failed to open the ROM file \"" + Configuration::getRomFileName() + "\". " + SDL_GetError());
		return false;
	}

	Sint64 fileSize = SDL_RWsize(file);
#ifdef __ANDROID__
    if (imported && fileSize != static_cast<Sint64>(AndroidRomValidation::Size)) {
        SDL_RWclose(file);
        reportRomError("The selected ROM has an unsupported size.");
        return false;
    }
#endif
	if (fileSize < MIN_ROM_IMAGE_SIZE)
	{
		SDL_RWclose(file);
		reportRomError("The ROM file \"" + Configuration::getRomFileName() + "\" is too small to be a Super Mario Bros. ROM image.");
		return false;
	}

	uint8_t* image = new uint8_t[static_cast<size_t>(fileSize)];
	size_t bytesRead = SDL_RWread(file, image, sizeof(uint8_t), static_cast<size_t>(fileSize));
	SDL_RWclose(file);

	// Every iNES image starts with the bytes "NES" followed by 0x1A.
	if (bytesRead != static_cast<size_t>(fileSize) || std::memcmp(image, "NES\x1A", 4) != 0)
	{
		delete[] image;
		reportRomError("The ROM file \"" + Configuration::getRomFileName() + "\" is incomplete or is not an iNES image.");
		return false;
	}

#ifdef __ANDROID__
    if (imported && !AndroidRomValidation::validRom(image,static_cast<size_t>(fileSize))) {
        delete[] image;
        reportRomError("The selected ROM is not the supported Super Mario Bros. PRG0 version.");
        return false;
    }
#endif
	romImage = image;
	return true;
}

#ifdef __ANDROID__
// Startup-only chooser. The Java Activity uses Android's document picker and
// copies a validated ROM into the normal app ROM directory; no live game is running.
static bool importMissingRom() {
    for (;;) {
        const SDL_MessageBoxButtonData buttons[] = {
            {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT,1,"Choose ROM"},
            {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT,0,"Exit"}
        };
        const SDL_MessageBoxData dialog = {SDL_MESSAGEBOX_INFORMATION,nullptr,
            "NES ROM required",
            "Choose your own unmodified Super Mario Bros. (World / JU, PRG0) .nes file. Other NES games are unsupported. The file will be copied into this app's ROM folder.",
            2,buttons,nullptr};
        int choice=0;
        if(SDL_ShowMessageBox(&dialog,&choice)!=0 || choice!=1) return false;
        if(!androidBoolean("requestRomPicker",false)) {
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR,"ROM picker","Could not open the document picker.",nullptr);
            continue;
        }
        int state=1;
        while(state==1) {
            SDL_Event event;
            while(SDL_PollEvent(&event)) {
                if(event.type==SDL_QUIT || event.type==SDL_APP_TERMINATING) return false;
            }
            state=androidPickerState();
            if(state==1) SDL_Delay(50);
        }
        if(state==2 && loadRomImage()) return true;
        // Cancel/invalid document: return to the explicit Choose ROM / Exit popup.
    }
}
#endif

/// <summary>
/// SDL Audio callback function.
/// </summary>
/// <param name="userdata"></param>
/// <param name="buffer"></param>
/// <param name="len"></param>
static void audioCallback(void* userdata, uint8_t* buffer, int len)
{
	if (smbEngine != nullptr)
	{
		smbEngine->audioCallback(buffer, len);
	}
    else if (len > 0)
    {
        std::memset(buffer, 0, static_cast<size_t>(len));
    }
}

/// <summary>
/// Initialize SDL2 and other libraries for use.
/// </summary>
/// <returns>true if initialization was successful.</returns>
static bool initialize()
{
	// Load the configuration file
	Configuration::initialize(CONFIG_FILE_NAME);

#ifndef __ANDROID__
	// Load the SMB ROM image
	if (!loadRomImage())
	{
		return false;
	}
#endif

	// Initialize SDL2
	if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER) < 0)
	{
		std::cout << "SDL_Init() failed during initialize(): " << SDL_GetError() << std::endl;
		return false;
	}

#ifdef __ANDROID__
    // Initialize SDL first so the startup popup and the asynchronous Android
    // document picker can dispatch lifecycle events while no window is drawing.
    bool missing=false;
    if (!loadRomImage(&missing) && (!missing || !importMissingRom())) {
        SDL_Quit();
        return false;
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
#endif
	// Create the SDL2 window
	window = SDL_CreateWindow(APP_TITLE, SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED,
		RENDER_WIDTH * Configuration::getRenderScale(), RENDER_HEIGHT * Configuration::getRenderScale(),
		SDL_WINDOW_OPENGL | SDL_WINDOW_ALLOW_HIGHDPI
#ifdef __ANDROID__
        | SDL_WINDOW_FULLSCREEN_DESKTOP
#endif
        );
	if (window == nullptr)
	{
		std::cout << "SDL_CreateWindow() failed during initialize(): " << SDL_GetError() << std::endl;
		return false;
	}

#ifdef __ANDROID__
    touchControls = new AndroidPresentation();
    touchControls->setCrtEnabled(androidBoolean("getCrtEnabled",true));
    if (!touchControls->initialize(window, Configuration::getVsyncEnabled())) {
        touchControls->shutdown();
        delete touchControls;
        touchControls = nullptr;
        return false;
    }
#else
	// Create the SDL2 renderer
	// SDL_HINT_RENDER_DRIVER is used to specify which render driver to use. Otherwise the default is Direct3D.
#ifndef __ANDROID__
	SDL_SetHint(SDL_HINT_RENDER_DRIVER, "opengl");
#endif
	renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED
		| (Configuration::getVsyncEnabled() ? SDL_RENDERER_PRESENTVSYNC : 0));
	if (renderer == nullptr)
	{
		std::cout << "SDL_CreateRenderer() failed during initialize(): " << SDL_GetError() << std::endl;
		return false;
	}

	// Get SDL2 renderer info and make sure it's an OpenGL/GLES renderer
	SDL_RendererInfo rendererInfo;
	SDL_GetRendererInfo(renderer, &rendererInfo);
	if (std::strncmp(rendererInfo.name, "opengl", 6) != 0
		&& std::strncmp(rendererInfo.name, "opengles", 8) != 0)
	{
		std::cout << "SDL_CreateRenderer() failed to create an OpenGL renderer" << std::endl;
		return false;
	}

	// Initialize OpenGL rendering backend.
	if (!loadOpenGLRendering())
	{
		std::cout << "Error: Couldn't initialize OpenGL extensions" << std::endl;
		return false;
	}

	// Uncomment this to use the scale3x shader
	//loadShaderProgram("scale3x.glsl");

	// Create the SDL2 texture that will be used for rendering the PPU
	texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, RENDER_WIDTH, RENDER_HEIGHT);
	if (texture == nullptr)
	{
		std::cout << "SDL_CreateTexture() failed during initialize(): " << SDL_GetError() << std::endl;
		return false;
	}

	if (Configuration::getScanlinesEnabled())
	{
		scanlineTexture = generateScanlineTexture(renderer);
	}

#endif

	// Set up custom palette, if configured
	if (!Configuration::getPaletteFileName().empty())
	{
		const uint32_t* palette = loadPalette(Configuration::getPaletteFileName());
		if (palette)
		{
			paletteRGB = palette;
		}
	}

#ifndef __ANDROID__
    // Keep the desktop path unchanged.
    touchControls = new TouchControls();
    touchControls->setScale(Configuration::getRenderScale());
#endif

	if (Configuration::getAudioEnabled())
	{
		// Initialize audio
		SDL_AudioSpec desiredSpec{};
		desiredSpec.freq = Configuration::getAudioFrequency();
		desiredSpec.format = AUDIO_S16SYS;
		desiredSpec.channels = 1;
		desiredSpec.samples = audioCallbackSamples;
		desiredSpec.callback = audioCallback;
		desiredSpec.userdata = NULL;

        // SDL adapts to the device but keeps the callback in requested native-endian signed 16-bit mono.
        audioOpened = SDL_OpenAudio(&desiredSpec, nullptr) == 0;
        if (!audioOpened) SDL_Log("SDL_OpenAudio failed: %s", SDL_GetError());
        else audioCallbackSamples = desiredSpec.samples;
        // Leave paused until PCM has been queued.
	}

	return true;
}

/// <summary>
/// Android vibrate helper - called from touch controls.
/// Calls MainActivity.vibrate(int) on the running activity. The method is looked up through the activity object
/// because FindClass() on SDL's native thread uses the system class loader and cannot see application classes.
/// </summary>
void androidVibrate(int ms)
{
#ifdef __ANDROID__
	JNIEnv* env = static_cast<JNIEnv*>(SDL_AndroidGetJNIEnv());
	jobject activity = static_cast<jobject>(SDL_AndroidGetActivity());
	if (env == nullptr || activity == nullptr)
	{
		return;
	}

	jclass clazz = env->GetObjectClass(activity);
	jmethodID method = (clazz != nullptr) ? env->GetMethodID(clazz, "vibrate", "(I)V") : nullptr;
	if (method != nullptr)
	{
		env->CallVoidMethod(activity, method, static_cast<jint>(ms));
	}

	// A missing method or a throwing callee leaves a pending Java exception; never let it reach the next JNI call.
	if (env->ExceptionCheck())
	{
		env->ExceptionClear();
	}
	if (clazz != nullptr)
	{
		env->DeleteLocalRef(clazz);
	}
	env->DeleteLocalRef(activity);
#else
	(void)ms;
#endif
}

/// <summary>
/// Shutdown libraries for exit.
/// </summary>
static void shutdown()
{
	if (gameController)
		SDL_GameControllerClose(gameController);

#ifdef __ANDROID__
    if (touchControls) touchControls->shutdown();
#endif
	delete touchControls;
	touchControls = nullptr;

    if (audioOpened) SDL_CloseAudio();

	delete[] romImage;
	romImage = nullptr;

#ifndef __ANDROID__
	SDL_DestroyTexture(scanlineTexture);
	SDL_DestroyTexture(texture);
	SDL_DestroyRenderer(renderer);
#endif
	SDL_DestroyWindow(window);

	SDL_Quit();
}

/// <summary>
/// Main loop of the program runs the game program: CPU, PPU, APU.
/// </summary>
static void mainLoop()
{
	SMBEngine engine(romImage);
	smbEngine = &engine;
	engine.reset();
    int audioWarmupFrames = audioWarmupFrameCount();

	bool running = true;
	bool paused = false; // true while the app is in the background (Android): no GL context to draw into
	int progStartTime = SDL_GetTicks();
	int frame = 0;
	while (running)
	{
		SDL_Event event;
		while (SDL_PollEvent(&event))
		{
			switch (event.type)
			{
			case SDL_QUIT:
				running = false;
				break;
			case SDL_WINDOWEVENT:
				switch (event.window.event)
				{
				case SDL_WINDOWEVENT_CLOSE:
					running = false;
					break;
#ifdef __ANDROID__
                case SDL_WINDOWEVENT_FOCUS_LOST:
                case SDL_WINDOWEVENT_SIZE_CHANGED:
                    if (touchControls) touchControls->releaseAll(engine.getController1());
                    break;
#endif
				}
				break;

			case SDL_CONTROLLERDEVICEADDED:
				if (!gameController && event.cdevice.which == 0)
				{
					gameController = SDL_GameControllerOpen(0);
				}
				break;

			case SDL_CONTROLLERDEVICEREMOVED:
				if (gameController && event.cdevice.which == 0)
				{
					SDL_GameControllerClose(gameController);
					gameController = 0;
				}
				break;

			case SDL_FINGERDOWN:
			case SDL_FINGERUP:
			case SDL_FINGERMOTION:
				if (smbEngine && touchControls) {
					touchControls->handleEvent(event, smbEngine->getController1());
				}
				break;

			case SDL_APP_WILLENTERBACKGROUND:
				paused = true;
                if (audioOpened) SDL_PauseAudio(1);
				// Touch release events are not delivered while backgrounded, so don't leave buttons held down.
				if (touchControls) {
					touchControls->releaseAll(engine.getController1());
				}
				break;

			case SDL_APP_DIDENTERFOREGROUND:
				paused = false;
                audioWarmupFrames = audioWarmupFrameCount();
				break;

			case SDL_APP_TERMINATING:
				running = false;
				break;

			default:
				break;
			}
		}

#ifdef __ANDROID__
        if (touchControls && touchControls->takeMenuRequest() && !paused) {
            if (audioOpened) SDL_PauseAudio(1);
            touchControls->releaseAll(engine.getController1());
            const SDL_MessageBoxButtonData buttons[] = {
                {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT | SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT,0,"Resume"},
                {0,2,touchControls->isCrtEnabled()?"CRT: Turn off":"CRT: Turn on"},
                {0,1,"Quit"}
            };
            const SDL_MessageBoxData dialog = {SDL_MESSAGEBOX_INFORMATION,window,"Menu","Game paused",3,buttons,nullptr};
            int choice=0;
            if (SDL_ShowMessageBox(&dialog,&choice)==0) {
                if (choice==1) running=false;
                else if (choice==2) {
                    const bool enabled=!touchControls->isCrtEnabled();
                    touchControls->setCrtEnabled(enabled);
                    saveAndroidCrt(enabled);
                }
            }
            audioWarmupFrames = audioWarmupFrameCount();
            frame=0;
            progStartTime=SDL_GetTicks();
            if (!running) break;
        }
#endif
		if (paused)
		{
			// Backgrounded: the GL context may be gone, so don't update or draw, and don't try to catch up on the
			// time that passed once the app comes back.
			SDL_Delay(50);
			frame = 0;
			progStartTime = SDL_GetTicks();
			continue;
		}

		// Combine every input source (keyboard, gamepad and on-screen touch buttons) into one state per button.
		// Touch state must be merged here: assigning keyboard/gamepad state alone would overwrite it every frame.
		struct InputMapping
		{
			ControllerButton button;
			SDL_Scancode key;
			SDL_GameControllerButton gamepadButton;
		};
		static const InputMapping inputMappings[] =
		{
			{ BUTTON_A,      SDL_SCANCODE_X,         SDL_CONTROLLER_BUTTON_A },
			{ BUTTON_B,      SDL_SCANCODE_Z,         SDL_CONTROLLER_BUTTON_X },
			{ BUTTON_SELECT, SDL_SCANCODE_BACKSPACE, SDL_CONTROLLER_BUTTON_BACK },
			{ BUTTON_START,  SDL_SCANCODE_RETURN,    SDL_CONTROLLER_BUTTON_START },
			{ BUTTON_UP,     SDL_SCANCODE_UP,        SDL_CONTROLLER_BUTTON_DPAD_UP },
			{ BUTTON_DOWN,   SDL_SCANCODE_DOWN,      SDL_CONTROLLER_BUTTON_DPAD_DOWN },
			{ BUTTON_LEFT,   SDL_SCANCODE_LEFT,      SDL_CONTROLLER_BUTTON_DPAD_LEFT },
			{ BUTTON_RIGHT,  SDL_SCANCODE_RIGHT,     SDL_CONTROLLER_BUTTON_DPAD_RIGHT }
		};

		const Uint8* keys = SDL_GetKeyboardState(NULL);
		for (const InputMapping& mapping : inputMappings)
		{
			bool down = keys[mapping.key]
				|| (gameController && SDL_GameControllerGetButton(gameController, mapping.gamepadButton))
				|| (touchControls && touchControls->isButtonDown(mapping.button));

			// Both emulated controllers mirror the same input, as in the original code.
			engine.getController1().setButtonState(mapping.button, down);
			engine.getController2().setButtonState(mapping.button, down);
		}

		if (keys[SDL_SCANCODE_R])
		{
			// Reset
			engine.reset();
		}
		if (keys[SDL_SCANCODE_ESCAPE])
		{
			// quit
			running = false;
			break;
		}
		if (keys[SDL_SCANCODE_F])
		{
			SDL_SetWindowFullscreen(window, SDL_WINDOW_FULLSCREEN_DESKTOP);
		}

		engine.update();
        if (audioWarmupFrames > 0 && --audioWarmupFrames == 0) SDL_PauseAudio(0);
		engine.render(renderBuffer);

#ifdef __ANDROID__
        if (touchControls) touchControls->render(renderBuffer);
#else
		// Render touch controls on top of game frame
		if (touchControls) {
			touchControls->render(renderBuffer);
		}

		// Updates the texture with new information from renderBuffer.
		SDL_UpdateTexture(texture, NULL, renderBuffer, sizeof(uint32_t) * RENDER_WIDTH);

		// New function to use OpenGL for presenting the texture as the backbuffer
		renderSDLOpenGLBackBuffer(window, texture);
#endif

		// Ensure that the framerate stays as close to the desired FPS as possible. If the frame was rendered faster,
		// then delay. If the frame was slower, reset time so that the game doesn't try to "catch up", going super-speed.
		int now = SDL_GetTicks();
		int delay = progStartTime + int(double(frame) * double(MS_PER_SEC) / double(Configuration::getFrameRate())) - now;
		if (delay > 0)
		{
			SDL_Delay(delay);
		}
		else
		{
			frame = 0;
			progStartTime = now;
		}
		frame++;
	}

	// `engine` goes out of scope here while the audio thread may still be running; make sure it stops using it.
    if (audioOpened) SDL_LockAudio();
	smbEngine = nullptr;
    if (audioOpened) SDL_UnlockAudio();
}

/// <summary>
/// Entry point to the program.
/// </summary>
/// <param name="argc"></param>
/// <param name="argv"></param>
/// <returns></returns>
int main(int argc, char** argv)
{
	if (!initialize())
	{
		std::cout << "Failed to initialize. Please check previous error messages for more information. The program will now exit.\n";
		return -1;
	}

	mainLoop();

	shutdown();

	return 0;
}

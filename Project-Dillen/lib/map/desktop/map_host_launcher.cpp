#include "map_host_launcher.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>

#include "gui_canvas.hpp"
#include "map_session.hpp"
#include "surface_renderer.hpp"
#ifdef DILLEN_DESKTOP_SMOKE
#include "map_host_smoke.hpp"
#endif

namespace dillen::map_host {
namespace {

struct Options {
    std::string session, content, output, package, mode, capture;
    int year = 0, month = 0, day = 0;
    bool hidden = false, once = false, smoke = false;
};

Options Parse(int count, char** args)
{
    Options result;
    for (int index = 1; index < count; ++index)
    {
        const std::string option = args[index];
        const auto value = [&]() {
            if (++index >= count || !*args[index]) throw std::invalid_argument("Missing value: " + option);
            return std::string(args[index]);
        };
        if (option == "--window") continue;
        if (option == "--session") result.session = value();
        else if (option == "--content-root") result.content = value();
        else if (option == "--export-map-input") result.output = value();
        else if (option == "--graphics-package") result.package = value();
        else if (option == "--capture") result.capture = value();
        else if (option == "--mode") result.mode = value();
        else if (option == "--headless") result.hidden = true;
        else if (option == "--quit-after-ready") result.once = true;
#ifdef DILLEN_DESKTOP_SMOKE
        else if (option == "--smoke") result.smoke = true;
#endif
        else if (option == "--date")
        {
            auto date = value();
            std::replace_if(date.begin(),date.end(),[](char ch) {return ch == '-' || ch == '/' || ch == '.';},' ');
            std::istringstream input(date);
            if (!(input >> result.year >> result.month >> result.day) || !input.eof() || result.year < 1)
                throw std::invalid_argument("Expected --date year.month.day");
        }
        else throw std::invalid_argument("Unknown native desktop option: " + option);
    }
#ifdef DILLEN_DEFAULT_DESKTOP_SESSION
    if (result.session.empty() && result.output.empty())
    {
        const auto* base = SDL_GetBasePath();
        if (!base) throw std::runtime_error(SDL_GetError());
        const auto path = (std::filesystem::u8path(base) / std::filesystem::u8path(DILLEN_DEFAULT_DESKTOP_SESSION))
            .lexically_normal().generic_u8string();
        result.session.assign(path.begin(),path.end());
    }
#endif
    if (result.session.empty()) throw std::invalid_argument("--session is required");
    if (result.hidden && !result.smoke) result.once = true;
    return result;
}

void Capture(const std::string& path, int width, int height)
{
    using Surface = std::unique_ptr<SDL_Surface,decltype(&SDL_DestroySurface)>;
    Surface image(SDL_CreateSurface(width,height,SDL_PIXELFORMAT_RGB24),SDL_DestroySurface);
    if (!image) throw std::runtime_error(SDL_GetError());
    glReadBuffer(GL_BACK);
    glPixelStorei(GL_PACK_ALIGNMENT,4);
    glReadPixels(0,0,width,height,GL_RGB,GL_UNSIGNED_BYTE,image->pixels);
    if (!SDL_FlipSurface(image.get(),SDL_FLIP_VERTICAL) || !SDL_SavePNG(image.get(),path.c_str()))
        throw std::runtime_error(SDL_GetError());
}

struct Video {
    Video()
    {
        if (!SDL_Init(SDL_INIT_VIDEO)) throw std::runtime_error(SDL_GetError());
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION,4);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION,3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,SDL_GL_CONTEXT_PROFILE_CORE);
        SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER,1);
    }
    ~Video() { SDL_Quit(); }
};

struct Context {
    SDL_GLContext context;
    explicit Context(SDL_Window* window) : context(SDL_GL_CreateContext(window))
    {
        if (!context) throw std::runtime_error(SDL_GetError());
        SDL_GL_SetSwapInterval(1);
        std::clog << "DILLEN_NATIVE_GL renderer=" << glGetString(GL_RENDERER)
                  << " version=" << glGetString(GL_VERSION) << std::endl;
    }
    ~Context() { SDL_GL_DestroyContext(context); }
};

using Clock = std::chrono::steady_clock;

int Desktop(dillen_map_handle handle, const Options& options, Clock::time_point start)
{
    Video video;
    const auto utf8Path = [](std::string_view value) {
        return std::filesystem::path(std::u8string(value.begin(),value.end()));
    };
    const auto path = options.package.empty() ? utf8Path(SDL_GetBasePath()) / "map.dgl"
                                               : utf8Path(options.package);
    using Window = std::unique_ptr<SDL_Window,decltype(&SDL_DestroyWindow)>;
    SDL_Point viewport{1280, 800};
#ifdef DILLEN_DESKTOP_SMOKE
    if (options.hidden && options.smoke) viewport = DesktopSmoke::Viewport(viewport);
#endif
    Window window(SDL_CreateWindow("Dillen",viewport.x,viewport.y,SDL_WINDOW_OPENGL|SDL_WINDOW_RESIZABLE
        |SDL_WINDOW_HIGH_PIXEL_DENSITY|SDL_WINDOW_HIDDEN),SDL_DestroyWindow);
    if (!window) throw std::runtime_error(SDL_GetError());
    Context context(window.get());
    SurfaceRenderer surface(handle,path);
    int width{}, height{};
    SDL_GetWindowSizeInPixels(window.get(),&width,&height);
    MapSession session(handle,window.get(),width,height);
    auto previous = Clock::now();
    bool first = true;
#ifdef DILLEN_DESKTOP_SMOKE
    DesktopSmoke smoke;
#endif
    for (;;)
    {
        SDL_Event event;
        while (SDL_PollEvent(&event))
        {
            if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) return 0;
            session.handle_event(event);
        }
        const auto now = Clock::now();
        const auto delta = std::chrono::duration<double>(now-previous).count();
        previous = now;
        SDL_GetWindowSizeInPixels(window.get(),&width,&height);
        session.pulse(delta,width,height);
        const auto frame = session.latest();
        if (frame->gui.quit_requested) return 0;
        if (width <= 0 || height <= 0 || (SDL_GetWindowFlags(window.get()) & SDL_WINDOW_MINIMIZED)
            || frame->width != width || frame->height != height)
        {
            SDL_Delay(10);
            continue;
        }
#ifdef DILLEN_DESKTOP_SMOKE
        if (options.smoke) smoke.CheckChainPixels(*frame, surface);
#endif
        surface.Draw(*frame,static_cast<float>(delta));
        const auto point = session.request_pick(*frame);
        while (const auto hover = surface.PollHover())
        {
#ifdef DILLEN_DESKTOP_SMOKE
            if (options.smoke) smoke.Observe(*hover);
#endif
            session.submit_hover({hover->pixelX,hover->pixelY},hover->revision,hover->dense);
        }
        if (point)
        {
            if (session.pick_is_click()) session.submit_pick(surface.Pick(point->x,point->y));
            else surface.QueueHover(point->x,point->y,frame->view_revision);
        }
        session.draw_gui(*frame);
        if (first && !options.capture.empty() && !options.smoke) Capture(options.capture,width,height);
        if (first)
        {
            if (!options.hidden && !SDL_ShowWindow(window.get())) throw std::runtime_error(SDL_GetError());
            std::clog << "DILLEN_MAP_READY gui=" << frame->gui.available << " size=" << width << "x" << height
                << " map_draws=" << surface.DrawCalls() << " elapsed_ms="
                << std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-start).count() << std::endl;
            first = false;
        }
#ifdef DILLEN_DESKTOP_SMOKE
        if (options.smoke && smoke.LobbyFrame(*frame))
            if (const char* lobbyPath = SDL_getenv("DILLEN_SMOKE_LOBBY_CAPTURE")) Capture(lobbyPath,width,height);
        if (options.smoke && smoke.NearFrame())
            if (const char* nearPath = SDL_getenv("DILLEN_SMOKE_NEAR_CAPTURE")) Capture(nearPath,width,height);
        if (options.smoke)
            if (const auto chainPath = smoke.ChainCapture(*frame); !chainPath.empty()) Capture(chainPath, width, height);
        if (options.smoke && smoke.Update(*frame,session,surface))
        {
            if (!options.capture.empty()) Capture(options.capture,width,height);
            std::clog << "DILLEN_MAP_INPUT_READY map_draws=" << surface.DrawCalls() << std::endl;
            return 0;
        }
#endif
        if (!SDL_GL_SwapWindow(window.get())) throw std::runtime_error(SDL_GetError());
        if (options.once) return 0;
    }
}

}

int Run(int argumentCount, char** arguments)
{
    try
    {
        const auto start = Clock::now();
        const auto options = Parse(argumentCount,arguments);
        std::unique_ptr<void,decltype(&dillen_map_destroy)> owner(dillen_map_create(),dillen_map_destroy);
        auto* handle = owner.get();
        if (!handle) throw std::runtime_error("Cannot create map session");
        if (!options.output.empty())
        {
            check_bridge(handle,dillen_map_export_session(handle,options.session.c_str(),options.content.c_str(),options.output.c_str()));
            return 0;
        }
        check_bridge(handle,dillen_map_prepare_at(handle,options.session.c_str(),options.content.c_str(),
            options.year,options.month,options.day));
        if (!options.mode.empty()) check_bridge(handle,dillen_map_refresh(handle,options.mode.c_str()));
        check_bridge(handle,dillen_gui_open(handle));
        return Desktop(handle,options,start);
    }
    catch (const std::exception& error)
    {
        std::cerr << "DILLEN_NATIVE_ERROR " << error.what() << std::endl;
        if (argumentCount == 1)
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR,"Dillen",error.what(),nullptr);
        return 1;
    }
}

}

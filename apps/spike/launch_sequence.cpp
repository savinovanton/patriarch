#include "launch_sequence.hpp"

#include "pat/core/file_io.hpp"
#include "pat/data/content_source.hpp"
#include "pat/engine/image_file.hpp"
#include "pat/engine/window.hpp"
#include "pat/loc/localizer.hpp"

#include <array>
#include <chrono>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace pat::spike {

namespace {

#ifdef _WIN32
constexpr std::array<std::string_view, 4> kStageKeys{
    "ui.startup.map", "ui.startup.renderer", "ui.startup.interface", "ui.startup.menu"};

constexpr COLORREF kInk = RGB(25, 28, 25);
constexpr COLORREF kPaper = RGB(232, 221, 193);
constexpr COLORREF kBrass = RGB(185, 157, 99);
constexpr std::array<const char*, 3> kPanoramas{
    "dynasty_legacy_panorama.jpg", "pause_estate_panorama.jpg", "winter_terrain_concept.jpg"};

// Every bitmap is selected into precisely one memory DC. Restore the original selection before
// deletion, including on partial allocation failure and every DPI/size change.
struct Bitmap {
    HDC dc = nullptr;
    HBITMAP handle = nullptr;
    HGDIOBJ previous = nullptr;
    void* bits = nullptr;
    int width = 0;
    int height = 0;

    Bitmap() = default;
    Bitmap(const Bitmap&) = delete;
    Bitmap& operator=(const Bitmap&) = delete;
    ~Bitmap() { reset(); }

    void swap(Bitmap& other) noexcept {
        std::swap(dc, other.dc);
        std::swap(handle, other.handle);
        std::swap(previous, other.previous);
        std::swap(bits, other.bits);
        std::swap(width, other.width);
        std::swap(height, other.height);
    }

    void reset() {
        if (previous != nullptr) {
            SelectObject(dc, previous);
        }
        if (handle != nullptr) {
            DeleteObject(handle);
        }
        if (dc != nullptr) {
            DeleteDC(dc);
        }
        dc = nullptr;
        handle = nullptr;
        previous = nullptr;
        bits = nullptr;
        width = height = 0;
    }

    bool create(int w, int h) {
        reset();
        if (w <= 0 || h <= 0) {
            return false;
        }
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = w;
        info.bmiHeader.biHeight = -h;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        dc = CreateCompatibleDC(nullptr);
        if (dc == nullptr) {
            return false;
        }
        handle = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (handle == nullptr) {
            reset();
            return false;
        }
        previous = SelectObject(dc, handle);
        width = w;
        height = h;
        return true;
    }

    bool load(const std::filesystem::path& path) {
        std::vector<std::uint8_t> pixels;
        engine::PixelSize size;
        if (!engine::decode_image_file(path, pixels, size) || !create(size.w, size.h)) {
            return false;
        }
        auto* destination = static_cast<std::uint8_t*>(bits);
        for (std::size_t i = 0; i < pixels.size(); i += 4) {
            destination[i] = pixels[i + 2];
            destination[i + 1] = pixels[i + 1];
            destination[i + 2] = pixels[i];
            destination[i + 3] = pixels[i + 3];
        }
        return true;
    }
};

void fill(HDC dc, RECT rectangle, COLORREF color) {
    const HBRUSH brush = CreateSolidBrush(color);
    FillRect(dc, &rectangle, brush);
    DeleteObject(brush);
}

void image_cover(HDC dc, const Bitmap& image, int width, int height) {
    if (image.handle == nullptr) {
        return;
    }
    const double scale =
        std::max(static_cast<double>(width) / image.width, static_cast<double>(height) / image.height);
    const int source_width = std::min(image.width, static_cast<int>(std::ceil(width / scale)));
    const int source_height = std::min(image.height, static_cast<int>(std::ceil(height / scale)));
    SetStretchBltMode(dc, HALFTONE);
    SetBrushOrgEx(dc, 0, 0, nullptr);
    StretchBlt(dc,
               0,
               0,
               width,
               height,
               image.dc,
               (image.width - source_width) / 2,
               (image.height - source_height) / 2,
               source_width,
               source_height,
               SRCCOPY);
}

void text(HDC dc,
          std::wstring_view value,
          RECT rectangle,
          int pixels,
          const wchar_t* family,
          UINT alignment = DT_LEFT,
          COLORREF color = kPaper) {
    const HFONT font = CreateFontW(-pixels,
                                   0,
                                   0,
                                   0,
                                   FW_NORMAL,
                                   FALSE,
                                   FALSE,
                                   FALSE,
                                   DEFAULT_CHARSET,
                                   OUT_DEFAULT_PRECIS,
                                   CLIP_DEFAULT_PRECIS,
                                   CLEARTYPE_QUALITY,
                                   DEFAULT_PITCH,
                                   family);
    const auto previous = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc,
              value.data(),
              static_cast<int>(value.size()),
              &rectangle,
              alignment | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
    SelectObject(dc, previous);
    DeleteObject(font);
}

std::wstring wide(std::string_view value) {
    if (value.empty()) {
        return {};
    }
    const int count = MultiByteToWideChar(
        CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), nullptr, 0);
    if (count <= 0) {
        return {};
    }
    std::wstring result(static_cast<std::size_t>(count), L'\0');
    MultiByteToWideChar(
        CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), result.data(), count);
    return result;
}
#endif

}  // namespace

struct LaunchSequence::Impl {
    LaunchDesc desc;
    std::atomic<LaunchStage> stage{LaunchStage::Map};
    std::atomic<bool> stop{false};
    std::atomic<bool> cancel{false};
    std::atomic<bool> complete{false};
    std::thread thread;
#ifdef _WIN32
    std::atomic<HWND> handle{nullptr};
    HWND foreground_at_start = nullptr;
    Bitmap card;
    Bitmap panorama;
    Bitmap savinov;
    Bitmap imperium;
    Bitmap background;
    Bitmap previous_background;
    Bitmap ink;
    bool large = false;
    bool dirty = true;
    LaunchStage painted_stage = LaunchStage::Map;
    std::wstring launching;
    std::array<std::wstring, 4> captions;
    std::size_t panorama_index = 0;
    double art_changed_at = 0.0;
    double fade_started_at = -1.0;
    std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
    std::array<std::filesystem::path, 2> fonts;
    std::array<bool, 2> fonts_added{};

    double elapsed() const {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    }

    void load_texts() {
        // Read only the tiny launch tables, not all game definitions before the first scene appears.
        data::MemorySource source("launch");
        for (const std::string_view language : {std::string_view("ru"), std::string_view("en")}) {
            const auto relative = std::string("loc/") + std::string(language) + "/startup.pd";
            // The alpha keeps its English UI in the same supplementary root the menu loads.
            const auto root =
                language == "en" ? std::filesystem::path{PATRIARCH_SPIKE_TEASER_DATA_DIR} : desc.data_directory;
            auto contents = core::read_file_text(root / relative);
            if (contents) {
                source.add(relative, std::move(contents).value());
            }
        }
        auto loaded = loc::load_localization(source);
        const std::string_view chain[] = {desc.language, "ru", "en"};
        loaded.localizer.set_chain(chain);
        const auto caption = [&](std::string_view key) {
            return loaded.localizer.resolves(key) ? wide(loaded.localizer.format(key)) : std::wstring{};
        };
        launching = caption("ui.startup.launching");
        for (std::size_t i = 0; i < captions.size(); ++i) {
            captions[i] = caption(kStageKeys[i]);
        }
    }

    void place(HWND window) {
        MONITORINFO monitor{sizeof(MONITORINFO), {}, {}, 0};
        GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTOPRIMARY), &monitor);
        RECT rectangle = large && desc.fullscreen ? monitor.rcMonitor : monitor.rcWork;
        if (!large) {
            const int side = launch_card_extent(static_cast<float>(GetDpiForWindow(window)) / 96.0f,
                                                rectangle.right - rectangle.left,
                                                rectangle.bottom - rectangle.top);
            rectangle.left += (rectangle.right - rectangle.left - side) / 2;
            rectangle.top += (rectangle.bottom - rectangle.top - side) / 2;
            rectangle.right = rectangle.left + side;
            rectangle.bottom = rectangle.top + side;
        } else if (!desc.fullscreen) {
            const auto size =
                engine::physical_size({1280, 720}, static_cast<float>(GetDpiForWindow(window)) / 96.0f);
            const double scale =
                std::min({1.0,
                          static_cast<double>(rectangle.right - rectangle.left) * 0.9 / size.w,
                          static_cast<double>(rectangle.bottom - rectangle.top) * 0.9 / size.h});
            const int width = static_cast<int>(size.w * scale);
            const int height = static_cast<int>(size.h * scale);
            rectangle.left += (rectangle.right - rectangle.left - width) / 2;
            rectangle.top += (rectangle.bottom - rectangle.top - height) / 2;
            rectangle.right = rectangle.left + width;
            rectangle.bottom = rectangle.top + height;
        }
        SetWindowPos(window,
                     nullptr,
                     rectangle.left,
                     rectangle.top,
                     rectangle.right - rectangle.left,
                     rectangle.bottom - rectangle.top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        dirty = true;
    }

    void brand(const Bitmap& mark, std::wstring_view name, int left, int top, int size, int width) {
        if (mark.handle != nullptr) {
            const BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
            AlphaBlend(background.dc, left, top, size, size, mark.dc, 0, 0, mark.width, mark.height, blend);
        }
        text(background.dc,
             name,
             {left + size + size / 3, top, left + width, top + size},
             std::max(10, size / 3),
             L"PT Sans Caption");
    }

    bool compose(HWND window) {
        RECT client{};
        GetClientRect(window, &client);
        const int width = client.right;
        const int height = client.bottom;
        if (!background.create(width, height)) {
            return false;
        }
        fill(background.dc, client, kInk);
        image_cover(background.dc, large ? panorama : card, width, height);
        const float scale =
            large ? std::min(static_cast<float>(width) / 1920.0f, static_cast<float>(height) / 1080.0f)
                  : static_cast<float>(width) / 400.0f;
        const int footer = large ? height * 3 / 4 : height * 86 / 100;
        if (large && ink.handle != nullptr) {
            const int fade_height = height / 5;
            for (int step = 0; step < 32; ++step) {
                const int top = footer - fade_height + fade_height * step / 32;
                const int bottom = footer - fade_height + fade_height * (step + 1) / 32;
                const BLENDFUNCTION blend{AC_SRC_OVER, 0, static_cast<BYTE>(step * 255 / 31), 0};
                AlphaBlend(background.dc, 0, top, width, bottom - top, ink.dc, 0, 0, 1, 1, blend);
            }
        }
        fill(background.dc, {0, footer, width, height}, kInk);
        painted_stage = stage.load();
        const auto& caption = large ? captions[static_cast<std::size_t>(painted_stage)] : launching;
        if (large) {
            const int margin = width * 6 / 100;
            text(background.dc,
                 L"PATRIARCH",
                 {margin, footer, width / 2, height * 85 / 100},
                 std::max(18, static_cast<int>(56.0f * scale)),
                 L"PT Serif");
            text(background.dc,
                 caption,
                 {margin, height * 85 / 100, width / 2, height * 92 / 100},
                 std::max(12, static_cast<int>(18.0f * scale)),
                 L"PT Sans Caption");
            const int mark = std::max(20, static_cast<int>(48.0f * scale));
            const int brand_width = std::max(mark * 4, width * 15 / 100);
            const int brand_top = height * 88 / 100;
            brand(savinov, L"SAVINOV GAMES", width - margin - brand_width * 2, brand_top, mark, brand_width);
            brand(imperium, L"IMPERIUM ENGINE", width - margin - brand_width, brand_top, mark, brand_width);
        } else {
            if (card.handle == nullptr) {
                text(background.dc,
                     L"PATRIARCH",
                     {width / 12, height / 3, width * 11 / 12, height * 2 / 3},
                     std::max(16, static_cast<int>(32.0f * scale)),
                     L"PT Serif",
                     DT_CENTER);
            }
            text(background.dc,
                 caption,
                 {width / 16, footer, width * 15 / 16, height - height / 25},
                 std::max(10, static_cast<int>(14.0f * scale)),
                 L"PT Sans Caption",
                 DT_CENTER);
        }
        dirty = false;
        return true;
    }

    RECT activity_rectangle(HWND window) const {
        RECT client{};
        GetClientRect(window, &client);
        const int left = large ? client.right * 6 / 100 : client.right / 4;
        const int width = large ? client.right / 5 : client.right / 2;
        const int top = large ? client.bottom * 94 / 100 : client.bottom * 96 / 100;
        return {left, top, left + width, top + std::max(2, static_cast<int>(client.bottom / 300))};
    }

    void paint(HWND window) {
        if (dirty || painted_stage != stage.load()) {
            compose(window);
        }
        PAINTSTRUCT paint{};
        const HDC dc = BeginPaint(window, &paint);
        if (background.handle != nullptr) {
            const auto rectangle = paint.rcPaint;
            BitBlt(dc,
                   rectangle.left,
                   rectangle.top,
                   rectangle.right - rectangle.left,
                   rectangle.bottom - rectangle.top,
                   background.dc,
                   rectangle.left,
                   rectangle.top,
                   SRCCOPY);
            if (previous_background.handle != nullptr && fade_started_at >= 0.0 &&
                previous_background.width == background.width &&
                previous_background.height == background.height) {
                const double opacity = std::clamp(1.0 - (elapsed() - fade_started_at) / 0.45, 0.0, 1.0);
                const BLENDFUNCTION blend{AC_SRC_OVER, 0, static_cast<BYTE>(opacity * 255.0), 0};
                AlphaBlend(dc,
                           0,
                           0,
                           background.width,
                           background.height,
                           previous_background.dc,
                           0,
                           0,
                           background.width,
                           background.height,
                           blend);
            }
            RECT activity = activity_rectangle(window);
            fill(dc, activity, RGB(68, 66, 51));
            const int extent = activity.right - activity.left;
            const int segment = std::max(1, extent / 5);
            activity.left += static_cast<int>(launch_activity(elapsed()) * (extent - segment));
            activity.right = activity.left + segment;
            fill(dc, activity, kBrass);
        } else {
            FillRect(dc, &paint.rcPaint, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        }
        EndPaint(window, &paint);
    }

    void tick(HWND window) {
        if (!large && launch_large_scene(elapsed(), complete.load())) {
            // The initial card is already on screen while the first large image is decoded.
            for (panorama_index = 0; panorama_index < kPanoramas.size(); ++panorama_index) {
                if (panorama.load(desc.art_directory / kPanoramas[panorama_index])) {
                    break;
                }
            }
            savinov.load(desc.art_directory / "savinov_games.png");
            imperium.load(desc.art_directory / "imperium_engine.png");
            if (!stop.load()) {
                large = true;
                art_changed_at = elapsed();
                place(window);
                InvalidateRect(window, nullptr, FALSE);
            }
        } else if (large && elapsed() - art_changed_at >= 8.0) {
            // Art cadence is independent of progress and never delays a ready menu.
            panorama_index = (panorama_index + 1) % kPanoramas.size();
            art_changed_at = elapsed();
            Bitmap next;
            if (next.load(desc.art_directory / kPanoramas[panorama_index]) && !stop.load()) {
                panorama.swap(next);
                previous_background.swap(background);
                fade_started_at = elapsed();
                dirty = true;
                InvalidateRect(window, nullptr, FALSE);
            }
        } else if (previous_background.handle != nullptr) {
            if (elapsed() - fade_started_at >= 0.45) {
                previous_background.reset();
                fade_started_at = -1.0;
            }
            InvalidateRect(window, nullptr, FALSE);
        } else if (painted_stage != stage.load()) {
            dirty = true;
            InvalidateRect(window, nullptr, FALSE);
        } else if (!IsIconic(window)) {
            const RECT activity = activity_rectangle(window);
            InvalidateRect(window, &activity, FALSE);
        }
    }

    static LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
        auto* self = reinterpret_cast<Impl*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            self = static_cast<Impl*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        if (self == nullptr) {
            return DefWindowProcW(window, message, wparam, lparam);
        }
        switch (message) {
            case WM_ERASEBKGND:
                return 1;
            case WM_PAINT:
                self->paint(window);
                return 0;
            case WM_TIMER:
                self->tick(window);
                return 0;
            case WM_DPICHANGED:
            case WM_DISPLAYCHANGE:
                self->place(window);
                InvalidateRect(window, nullptr, FALSE);
                return 0;
            case WM_SIZE:
                self->dirty = true;
                return 0;
            case WM_CLOSE:
                self->cancel = true;
                self->stop = true;
                ShowWindow(window, SW_HIDE);
                return 0;
            case WM_KEYDOWN:
                if (wparam == VK_ESCAPE) {
                    SendMessageW(window, WM_CLOSE, 0, 0);
                    return 0;
                }
                break;
            default:
                break;
        }
        return DefWindowProcW(window, message, wparam, lparam);
    }

    void run() {
        // SDL owns the main thread's DPI policy. This affects only the native launch thread.
        const auto previous_dpi = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        load_texts();
        card.load(desc.art_directory / "launch_card.jpg");
        fonts = {desc.font_directory / "pt-serif/PT_Serif-Web-Regular.ttf",
                 desc.font_directory / "pt-sans-caption/PT_Sans-Caption-Web-Regular.ttf"};
        for (std::size_t i = 0; i < fonts.size(); ++i) {
            fonts_added[i] = AddFontResourceExW(fonts[i].c_str(), FR_PRIVATE, nullptr) != 0;
        }
        ink.create(1, 1);
        if (ink.bits != nullptr) {
            *static_cast<std::uint32_t*>(ink.bits) = 0xff191c19;
        }
        constexpr const wchar_t* kClass = L"PatriarchLaunchScene";
        const HINSTANCE instance = GetModuleHandleW(nullptr);
        WNDCLASSW type{};
        type.lpfnWndProc = procedure;
        type.hInstance = instance;
        type.hCursor = LoadCursor(nullptr, IDC_ARROW);
        type.lpszClassName = kClass;
        const ATOM registered = RegisterClassW(&type);
        HWND window = nullptr;
        if (registered != 0 && !stop.load()) {
            window = CreateWindowExW(WS_EX_APPWINDOW,
                                     kClass,
                                     L"PATRIARCH",
                                     WS_POPUP,
                                     0,
                                     0,
                                     1,
                                     1,
                                     nullptr,
                                     nullptr,
                                     instance,
                                     this);
        }
        if (window != nullptr) {
            handle = window;
            place(window);
            // Compose before showing: neither the native window nor the game reveals a black frame.
            if (compose(window) && !stop.load()) {
                ShowWindow(window,
                           GetForegroundWindow() == foreground_at_start ? SW_SHOWNORMAL : SW_SHOWNOACTIVATE);
                UpdateWindow(window);
            }
            SetTimer(window, 1, 33, nullptr);
            while (!stop.load()) {
                MSG message{};
                if (GetMessageW(&message, nullptr, 0, 0) <= 0) {
                    break;
                }
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
            KillTimer(window, 1);
            handle = nullptr;
            DestroyWindow(window);
        }
        if (registered != 0) {
            UnregisterClassW(kClass, instance);
        }
        // A memory DC created with a null source belongs to this thread. Release its selected DIB
        // before the thread exits, rather than leaving cleanup to the main-thread Impl destructor.
        previous_background.reset();
        background.reset();
        imperium.reset();
        savinov.reset();
        panorama.reset();
        card.reset();
        ink.reset();
        for (std::size_t i = 0; i < fonts.size(); ++i) {
            if (fonts_added[i]) {
                RemoveFontResourceExW(fonts[i].c_str(), FR_PRIVATE, nullptr);
            }
        }
        if (previous_dpi != nullptr) {
            SetThreadDpiAwarenessContext(previous_dpi);
        }
    }
#endif
};

LaunchSequence::LaunchSequence(LaunchDesc desc) : impl_(std::make_unique<Impl>()) {
    impl_->desc = std::move(desc);
#ifdef _WIN32
    if (impl_->desc.enabled) {
        impl_->foreground_at_start = GetForegroundWindow();
        impl_->thread = std::thread([this] { impl_->run(); });
    }
#else
    impl_->desc.enabled = false;
#endif
}

LaunchSequence::~LaunchSequence() {
    impl_->stop = true;
#ifdef _WIN32
    if (const HWND window = impl_->handle.load()) {
        PostMessageW(window, WM_NULL, 0, 0);
    }
#endif
    if (impl_->thread.joinable()) {
        impl_->thread.join();
    }
}

bool LaunchSequence::enabled() const noexcept {
    return impl_->desc.enabled;
}
bool LaunchSequence::cancelled() const noexcept {
    return impl_->cancel.load();
}
void LaunchSequence::set_stage(LaunchStage stage) noexcept {
    impl_->stage = stage;
}

void LaunchSequence::first_frame_presented(engine::Window& window) {
    if (!enabled() || impl_->complete.exchange(true) || cancelled()) {
        return;
    }
#ifdef _WIN32
    const auto native = static_cast<HWND>(window.native_handle());
    const HWND launch = impl_->handle.load();
    const bool foreground = launch != nullptr && GetForegroundWindow() == launch;
    // SDL_ShowWindow must run on main. Temporarily prevent activation even on SDL backends which
    // activate a shown window; restore the native style before handing over focus deliberately.
    const LONG_PTR style = GetWindowLongPtrW(native, GWL_EXSTYLE);
    SetWindowLongPtrW(native, GWL_EXSTYLE, style | WS_EX_NOACTIVATE);
    window.show();
    SetWindowLongPtrW(native, GWL_EXSTYLE, style);
    if (foreground && GetForegroundWindow() == launch) {
        SetForegroundWindow(native);
    }
#else
    window.show();
#endif
    impl_->stop = true;
#ifdef _WIN32
    if (const HWND active = impl_->handle.load()) {
        PostMessageW(active, WM_NULL, 0, 0);
    }
#endif
}

}  // namespace pat::spike

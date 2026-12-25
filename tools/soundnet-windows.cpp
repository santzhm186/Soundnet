#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <uxtheme.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cwctype>
#include <filesystem>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "../platform/NodeCatalog.hpp"
#include "../platform/NodeSpec.hpp"
#include "../platform/windows/StudioTheme.hpp"
#include "../platform/windows/WindowsStudio.hpp"
#include "../ui/CanvasZones.hpp"

#ifdef _MSC_VER
#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
#endif

namespace {

namespace th = tri::win32::theme;

constexpr wchar_t kWindowClass[] = L"SoundnetStudioWindow";
constexpr int kSearch = 1001;
constexpr int kPalette = 1002;
constexpr int kStatus = 1003;
constexpr int kNew = 1101;
constexpr int kOpen = 1102;
constexpr int kSave = 1103;
constexpr int kPlay = 1104;
constexpr int kStop = 1105;
constexpr int kPanic = 1106;
constexpr int kSaveAs = 1107;
constexpr int kUndo = 1108;
constexpr int kRedo = 1109;
constexpr int kScroll = 1110;
constexpr int kFit = 1111;
constexpr int kDeleteNode = 1112;
constexpr int kFieldStart = 3000;
constexpr UINT_PTR kTimer = 1;
constexpr UINT_PTR kHoverSubclass = 1;
constexpr double kMinZoom = 0.125;
constexpr double kMaxZoom = 2.5;
constexpr int kCardWidth = 174;
constexpr int kCardHeaderH = 29;
constexpr int kPortRowH = 22;
constexpr int kPreviewRowH = 19;
constexpr int kZoneHeaderDp = 30;

constexpr DWORD kDwmUseImmersiveDarkMode = 20;
constexpr DWORD kDwmBorderColor = 34;
constexpr DWORD kDwmCaptionColor = 35;
constexpr DWORD kDwmTextColor = 36;

struct GdiplusGuard {
    ULONG_PTR token = 0;
    GdiplusGuard() {
        Gdiplus::GdiplusStartupInput input;
        Gdiplus::GdiplusStartup(&token, &input, nullptr);
    }
    ~GdiplusGuard() {
        if (token) Gdiplus::GdiplusShutdown(token);
    }
    GdiplusGuard(const GdiplusGuard&) = delete;
    GdiplusGuard& operator=(const GdiplusGuard&) = delete;
};

std::wstring wide(std::string_view value) {
    if (value.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), int(value.size()), nullptr, 0);
    if (size <= 0) return L"?";
    std::wstring result(size, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), int(value.size()), result.data(), size);
    return result;
}

std::string narrow(std::wstring_view value) {
    if (value.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), int(value.size()), nullptr, 0, nullptr, nullptr);
    if (size <= 0) return {};
    std::string result(size, '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), int(value.size()), result.data(), size, nullptr, nullptr);
    return result;
}

std::wstring localizedText(int nodeType, const char* raw) {
    if (!raw || !*raw) return {};
    if (const char* zh = tri::nodeTranslation(nodeType, raw, false)) return wide(zh);
    return wide(raw);
}

std::wstring formatNumber(double value) {
    wchar_t buf[64]{};
    if (std::abs(value - std::round(value)) < 1e-4 && std::abs(value) < 1e7) {
        swprintf_s(buf, L"%.0f", std::round(value));
    } else {
        swprintf_s(buf, L"%.4g", value);
    }
    return buf;
}

std::wstring formatFullNumber(double value) {
    wchar_t buf[64]{};
    swprintf_s(buf, L"%.7g", value);
    return buf;
}

// Accept local JSON files only. Raw device names, alternate streams and
// network shares must not be opened via the shell entry points.
bool localProject(std::filesystem::path& path) {
    if (path.empty() || _wcsicmp(path.extension().c_str(), L".json") != 0) return false;
    std::error_code error;
    auto full = std::filesystem::absolute(path, error).lexically_normal();
    if (error || full.root_name().native().size() != 2 ||
        full.relative_path().native().find(L':') != std::wstring::npos) return false;
    switch (GetDriveTypeW(full.root_path().c_str())) {
        case DRIVE_FIXED: case DRIVE_REMOVABLE: case DRIVE_RAMDISK: case DRIVE_CDROM: break;
        default: return false;
    }
    if (!std::filesystem::is_regular_file(full, error)) return false;
    path = std::move(full);
    return true;
}

std::filesystem::path droppedProject(HDROP drop) {
    std::wstring path;
    if (DragQueryFileW(drop, 0xffffffff, nullptr, 0) == 1) {
        const UINT size = DragQueryFileW(drop, 0, nullptr, 0);
        path.resize(size + 1);
        path.resize(DragQueryFileW(drop, 0, path.data(), size + 1));
    }
    DragFinish(drop);
    return path;
}

HICON createStudioIcon(int size) {
    Gdiplus::Bitmap bmp(size, size, PixelFormat32bppARGB);
    Gdiplus::Graphics g(&bmp);
    g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
    g.Clear(Gdiplus::Color(0, 0, 0, 0));

    const float pad = size * 0.06f;
    const float w = size - pad * 2.0f;
    const float r = size * 0.24f;
    Gdiplus::LinearGradientBrush bg(
        Gdiplus::PointF(0.0f, pad), Gdiplus::PointF(0.0f, size - pad),
        th::gdip(th::kBgSurface), th::gdip(th::kBgCanvas));
    th::fillRoundedRect(g, pad, pad, w, w, r, bg);

    Gdiplus::Pen rim(th::gdip(th::kAccentPrimary, 210), std::max(1.0f, size * 0.055f));
    th::strokeRoundedRect(g, pad + 0.5f, pad + 0.5f, w - 1.0f, w - 1.0f, r, rim);

    // Stylized modular signal patch inside icon
    const float x1 = size * 0.25f, y1 = size * 0.62f;
    const float x2 = size * 0.50f, y2 = size * 0.36f;
    const float x3 = size * 0.75f, y3 = size * 0.54f;
    Gdiplus::Pen wire(th::gdip(th::kAccentBright, 240), std::max(1.4f, size * 0.08f));
    wire.SetStartCap(Gdiplus::LineCapRound);
    wire.SetEndCap(Gdiplus::LineCapRound);
    g.DrawBezier(&wire, x1, y1, x1 + size * 0.14f, y1, x2 - size * 0.14f, y2, x2, y2);
    Gdiplus::Pen wire2(th::gdip(th::kSignalOk, 240), std::max(1.4f, size * 0.08f));
    wire2.SetStartCap(Gdiplus::LineCapRound);
    wire2.SetEndCap(Gdiplus::LineCapRound);
    g.DrawBezier(&wire2, x2, y2, x2 + size * 0.14f, y2, x3 - size * 0.14f, y3, x3, y3);

    const float dotR = std::max(1.6f, size * 0.105f);
    auto dot = [&](float cx, float cy, th::Rgb c) {
        Gdiplus::SolidBrush b(th::gdip(c));
        g.FillEllipse(&b, cx - dotR, cy - dotR, dotR * 2.0f, dotR * 2.0f);
    };
    dot(x1, y1, th::kAccentBright);
    dot(x2, y2, th::kAccentSecondary);
    dot(x3, y3, th::kSignalOk);

    HICON icon = nullptr;
    bmp.GetHICON(&icon);
    return icon;
}

struct PortHit {
    tri::InstanceID node = 0;
    std::string id;
    bool output = false;
    explicit operator bool() const { return node != 0 && !id.empty(); }
    bool operator==(const PortHit& o) const {
        return node == o.node && output == o.output && id == o.id;
    }
    bool operator!=(const PortHit& o) const { return !(*this == o); }
};

struct CardPreviewRow {
    std::wstring name;
    std::wstring value;
    int waveformKind = -1; // 0=sine,1=square,2=saw,3=tri if enum matches waveform names
};

int detectWaveformKind(const tri::ParamSpec& param, int optionIndex) {
    if (!param.options || param.optionCount < 4 || optionIndex < 0 || optionIndex >= param.optionCount)
        return -1;
    const auto matches = [&](int idx, const char* zh, const char* en) {
        const std::string_view s = param.options[idx] ? param.options[idx] : "";
        return s == zh || s == en;
    };
    if (matches(0, "正弦", "Sine") && matches(1, "方波", "Square") &&
        matches(2, "锯齿", "Saw") && matches(3, "三角", "Triangle")) {
        return optionIndex < 4 ? optionIndex : -1;
    }
    return -1;
}

struct InspectorField {
    HWND label = nullptr;
    HWND edit = nullptr;
    int parameter = -1;
    std::string textID;
    std::wstring title;
    std::wstring unit;
    bool choices = false;
    bool multiline = false;
    bool readOnly = false;
    bool hasSlider = false;
    bool discrete = false;
    double minVal = 0.0;
    double maxVal = 1.0;
    double currentVal = 0.0;
    std::wstring initial;
    RECT cardRect{};
    RECT editFrame{};
    RECT sliderRect{};
    bool visible = false;
};

struct CategoryTab {
    const wchar_t* label;
    const char* filter; // nullptr = all, "__util__" = utility categories
};

constexpr std::array<CategoryTab, 5> kCategoryTabs = {{
    {L"全部", nullptr},
    {L"音符", "音符"},
    {L"发声", "发声"},
    {L"处理", "声音处理"},
    {L"辅助", "__util__"}
}};

enum class CanvasHudHit { None, ZoomOut, ZoomIn, Fit };

class StudioWindow {
    HINSTANCE instance_{};
    HWND window_ = nullptr;
    HWND search_ = nullptr, palette_ = nullptr, status_ = nullptr;
    HWND newButton_ = nullptr, openButton_ = nullptr, saveButton_ = nullptr, saveAsButton_ = nullptr;
    HWND playButton_ = nullptr, stopButton_ = nullptr, panicButton_ = nullptr;
    HWND undoButton_ = nullptr, redoButton_ = nullptr, fitButton_ = nullptr;
    HWND deleteButton_ = nullptr, inspectorTitle_ = nullptr, scroll_ = nullptr;
    std::vector<InspectorField> fields_;
    int firstField_ = 0;
    tri::win32::WindowsStudio studio_;

    PortHit cableStart_{};
    PortHit hoverPort_{};
    POINT mouse_{}, anchor_{};
    bool panning_ = false;
    tri::InstanceID movingNode_ = 0;
    tri::InstanceID hoverNode_ = 0;
    int draggingSlider_ = -1;
    int categoryFilter_ = 0;
    int hoverCategory_ = -1;
    int hoverPaletteRow_ = -1;
    HWND hoverControl_ = nullptr;
    CanvasHudHit hoverHud_ = CanvasHudHit::None;

    UINT dpi_ = 96;
    double uiScale_ = 1.0;
    HFONT font_ = nullptr;
    HFONT fontSmall_ = nullptr;
    HFONT fontBold_ = nullptr;
    HICON iconSmall_ = nullptr;
    HICON iconLarge_ = nullptr;
    HBRUSH inputBrush_ = nullptr;
    HBRUSH inputReadOnlyBrush_ = nullptr;
    HBRUSH sidebarBrush_ = nullptr;
    HBRUSH panelCardBrush_ = nullptr;
    double zoom_ = 1.0, panX_ = 0.0, panY_ = 0.0;
    std::wstring statusText_ = L"就绪";
    bool statusIsError_ = false;
    int visiblePaletteCount_ = 0;

    // Cached layout geometry for hit-testing & custom painting
    RECT searchBoxRect_{};
    RECT paletteFrameRect_{};
    RECT transportWellRect_{};
    RECT transportBadgeRect_{};
    RECT inspectorHeaderRect_{};
    std::array<RECT, kCategoryTabs.size()> categoryRects_{};
    RECT hudBarRect_{};
    RECT hudZoomOutRect_{};
    RECT hudZoomInRect_{};
    RECT hudFitRect_{};

    int px(int n) const { return MulDiv(n, int(dpi_), 96); }
    int upx(int n) const { return int(std::round(n * uiScale_)); }
    double scale() const { return zoom_ * double(dpi_) / 96.0; }
    int scaled(int n) const { return int(std::round(n * scale())); }

    void updateScaleForClient(int clientW) {
        const double rawDpi = double(dpi_) / 96.0;
        // On high-DPI 1440px displays, keep chrome comfortable while preventing sidebar squeeze.
        const double widthCap = clientW > 0 ? std::clamp(double(clientW) / 1180.0, 0.92, rawDpi) : rawDpi;
        uiScale_ = std::clamp(std::min(rawDpi, std::max(1.0, widthCap)), 1.0, 1.5);
    }

    int toolbarHeight() const { return upx(50); }
    int statusHeight() const { return upx(28); }
    int leftWidth(int clientW) const {
        return std::min(upx(226), std::max(188, clientW * 18 / 100));
    }
    int rightWidth(int clientW) const {
        return std::min(upx(286), std::max(232, clientW * 22 / 100));
    }

    static StudioWindow* self(HWND hwnd) {
        return reinterpret_cast<StudioWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    static LRESULT CALLBACK windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
        StudioWindow* object = self(hwnd);
        if (message == WM_NCCREATE) {
            auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
            object = static_cast<StudioWindow*>(create->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(object));
            object->window_ = hwnd;
        }
        return object ? object->handle(message, wParam, lParam) : DefWindowProcW(hwnd, message, wParam, lParam);
    }

    static LRESULT CALLBACK childHoverProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam,
                                           UINT_PTR, DWORD_PTR refData) {
        auto* win = reinterpret_cast<StudioWindow*>(refData);
        if (msg == WM_MOUSEMOVE) {
            if (win->hoverControl_ != hwnd) {
                win->hoverControl_ = hwnd;
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&tme);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            if (hwnd == win->palette_) {
                POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
                const LRESULT item = SendMessageW(hwnd, LB_ITEMFROMPOINT, 0, MAKELPARAM(pt.x, pt.y));
                const int row = HIWORD(item) == 0 ? int(LOWORD(item)) : -1;
                if (row != win->hoverPaletteRow_) {
                    win->hoverPaletteRow_ = row;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
        } else if (msg == WM_MOUSELEAVE) {
            if (win->hoverControl_ == hwnd) {
                win->hoverControl_ = nullptr;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            if (hwnd == win->palette_ && win->hoverPaletteRow_ != -1) {
                win->hoverPaletteRow_ = -1;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
        return DefSubclassProc(hwnd, msg, wParam, lParam);
    }

    void installHoverTracking(HWND control) {
        if (control) SetWindowSubclass(control, childHoverProc, kHoverSubclass, reinterpret_cast<DWORD_PTR>(this));
    }

    RECT canvasRect() const {
        RECT rect{};
        GetClientRect(window_, &rect);
        const int w = rect.right - rect.left;
        rect.left = leftWidth(w);
        rect.top = toolbarHeight();
        rect.right = std::max<LONG>(rect.left + upx(120), rect.right - rightWidth(w));
        rect.bottom = std::max<LONG>(rect.top + upx(100), rect.bottom - statusHeight());
        return rect;
    }

    POINT worldToScreen(double x, double y) const {
        const RECT rect = canvasRect();
        return {
            rect.left + upx(20) + LONG(std::round((x + panX_) * scale())),
            rect.top + upx(kZoneHeaderDp + 14) + LONG(std::round((y + panY_) * scale()))
        };
    }

    const tri::GraphNode* node(tri::InstanceID id) const {
        for (const auto& item : studio_.graph().nodes) if (item.id == id) return &item;
        return nullptr;
    }

    static std::vector<CardPreviewRow> cardPreviews(const tri::GraphNode& item, bool playing) {
        std::vector<CardPreviewRow> rows;
        const auto* spec = item.unavailable ? nullptr : tri::nodeSpec(item.type);
        if (!spec) return rows;
        if (spec->environmentRole == tri::EnvironmentRole::Timecode) {
            rows.push_back({L"状态", playing ? L"处理中" : L"待机", -1});
            return rows;
        }
        for (int id : spec->params) {
            const auto* param = tri::nodeParamSpec(item.type, id);
            if (!param || !param->info || param->hidden || id == spec->triggerParameter) continue;
            const auto& info = *param->info;
            const float raw = tri::graphParamValue(item, id);
            CardPreviewRow row;
            row.name = localizedText(item.type, info.name ? info.name : param->key);
            if (param->options && param->optionCount) {
                const int idx = std::clamp(int(std::lround(raw)), 0, int(param->optionCount) - 1);
                row.value = localizedText(item.type, param->options[idx]);
                row.waveformKind = detectWaveformKind(*param, idx);
            } else {
                row.value = formatNumber(double(raw));
                if (info.unit && *info.unit) {
                    row.value += L" ";
                    row.value += wide(info.unit);
                }
            }
            rows.push_back(std::move(row));
            if (rows.size() >= 2) break;
        }
        return rows;
    }

    static int cardHeight(const tri::GraphNode& item) {
        const auto* spec = item.unavailable ? nullptr : tri::nodeSpec(item.type);
        const int ports = spec ? std::max(int(spec->inputs.size()), int(spec->outputs.size())) : 1;
        const int portArea = std::max(1, ports) * kPortRowH + 8;
        int previewCount = 0;
        if (spec) {
            if (spec->environmentRole == tri::EnvironmentRole::Timecode) {
                previewCount = 1;
            } else {
                for (int id : spec->params) {
                    const auto* param = tri::nodeParamSpec(item.type, id);
                    if (!param || !param->info || param->hidden || id == spec->triggerParameter) continue;
                    ++previewCount;
                    if (previewCount >= 2) break;
                }
            }
        }
        const int previewArea = previewCount > 0 ? (10 + previewCount * kPreviewRowH + 6) : 6;
        return kCardHeaderH + portArea + previewArea;
    }

    RECT nodeRect(const tri::GraphNode& item) const {
        POINT top = worldToScreen(item.x, item.y);
        if (item.id == movingNode_) {
            top.x += mouse_.x - anchor_.x;
            top.y += mouse_.y - anchor_.y;
        }
        return {top.x, top.y, top.x + scaled(kCardWidth), top.y + scaled(cardHeight(item))};
    }

    void fitCanvas() {
        const auto& nodes = studio_.graph().nodes;
        zoom_ = 1.0;
        panX_ = panY_ = 0.0;
        if (!nodes.empty()) {
            double left = nodes.front().x, right = left, top = nodes.front().y, bottom = top;
            for (const auto& item : nodes) {
                left = std::min(left, double(item.x));
                top = std::min(top, double(item.y));
                right = std::max(right, double(item.x) + kCardWidth);
                bottom = std::max(bottom, double(item.y) + cardHeight(item));
            }
            const auto rect = canvasRect();
            const double padX = double(upx(28));
            const double padTop = double(upx(kZoneHeaderDp + 16));
            const double padBottom = double(upx(46));
            const double width = std::max(80.0, double(rect.right - rect.left) - padX * 2.0);
            const double height = std::max(80.0, double(rect.bottom - rect.top) - padTop - padBottom);
            const double fit = std::min(width / std::max(1.0, right - left),
                                        height / std::max(1.0, bottom - top));
            zoom_ = std::clamp(fit * 96.0 / double(dpi_), kMinZoom, 1.15);
            const double sc = scale();
            const double availW = double(rect.right - rect.left - 2 * upx(20));
            const double availH = double(rect.bottom - rect.top - upx(kZoneHeaderDp + 14) - padBottom);
            panX_ = (availW / sc - (right + left)) * 0.5;
            panY_ = (availH / sc - (bottom + top)) * 0.5;
        }
        invalidateCanvas();
    }

    void zoomBy(double factor) {
        const RECT rect = canvasRect();
        const POINT center{(rect.left + rect.right) / 2, (rect.top + rect.bottom) / 2};
        const double oldScale = scale();
        zoom_ = std::clamp(zoom_ * factor, kMinZoom, kMaxZoom);
        const double diff = 1.0 / scale() - 1.0 / oldScale;
        panX_ += (center.x - rect.left - upx(20)) * diff;
        panY_ += (center.y - rect.top - upx(kZoneHeaderDp + 14)) * diff;
        invalidateCanvas();
        invalidateStatusBar();
    }

    POINT portPoint(const tri::GraphNode& item, bool input, int index) const {
        const RECT rect = nodeRect(item);
        return {input ? rect.left : rect.right,
                rect.top + scaled(kCardHeaderH + 14 + index * kPortRowH)};
    }

    POINT portPoint(const tri::GraphNode& item, bool input, std::string_view id) const {
        const int index = tri::nodePortIndex(item.type, input, std::string(id).c_str());
        return portPoint(item, input, index < 0 ? 0 : index);
    }

    PortHit portAt(POINT point) const {
        const int radius = std::max(upx(6), scaled(10));
        for (auto it = studio_.graph().nodes.rbegin(); it != studio_.graph().nodes.rend(); ++it) {
            const auto* spec = it->unavailable ? nullptr : tri::nodeSpec(it->type);
            if (!spec) continue;
            for (size_t i = 0; i < spec->inputs.size(); ++i) {
                const POINT p = portPoint(*it, true, int(i));
                if (std::abs(p.x - point.x) <= radius && std::abs(p.y - point.y) <= radius)
                    return {it->id, spec->inputs[i].id, false};
            }
            for (size_t i = 0; i < spec->outputs.size(); ++i) {
                const POINT p = portPoint(*it, false, int(i));
                if (std::abs(p.x - point.x) <= radius && std::abs(p.y - point.y) <= radius)
                    return {it->id, spec->outputs[i].id, true};
            }
        }
        return {};
    }

    tri::InstanceID nodeAt(POINT point) const {
        for (auto it = studio_.graph().nodes.rbegin(); it != studio_.graph().nodes.rend(); ++it) {
            RECT rect = nodeRect(*it);
            if (PtInRect(&rect, point)) return it->id;
        }
        return 0;
    }

    CanvasHudHit canvasHudAt(POINT pt) const {
        if (PtInRect(&hudZoomOutRect_, pt)) return CanvasHudHit::ZoomOut;
        if (PtInRect(&hudZoomInRect_, pt)) return CanvasHudHit::ZoomIn;
        if (PtInRect(&hudFitRect_, pt)) return CanvasHudHit::Fit;
        return CanvasHudHit::None;
    }

    void invalidateCanvas() const {
        const RECT rect = canvasRect();
        InvalidateRect(window_, &rect, FALSE);
    }

    void invalidateToolbar() const {
        RECT r{};
        GetClientRect(window_, &r);
        r.bottom = toolbarHeight();
        InvalidateRect(window_, &r, FALSE);
    }

    void invalidateStatusBar() const {
        RECT r{};
        GetClientRect(window_, &r);
        r.top = std::max<LONG>(0, r.bottom - statusHeight());
        InvalidateRect(window_, &r, FALSE);
    }

    void invalidateInspector() const {
        RECT r{};
        GetClientRect(window_, &r);
        r.left = canvasRect().right;
        r.top = toolbarHeight();
        r.bottom = std::max<LONG>(r.top, r.bottom - statusHeight());
        InvalidateRect(window_, &r, FALSE);
    }

    void invalidateSidebarHeader() const {
        RECT r{};
        GetClientRect(window_, &r);
        r.right = canvasRect().left;
        r.top = toolbarHeight();
        r.bottom = paletteFrameRect_.top + upx(2);
        InvalidateRect(window_, &r, FALSE);
    }

    void refreshTitle() {
        const auto name = studio_.path().empty() ? L"未命名工程" : studio_.path().filename().wstring();
        const auto title = (studio_.dirty() ? L"* " : L"") + name + L" — Soundnet Studio";
        SetWindowTextW(window_, title.c_str());
        EnableWindow(undoButton_, studio_.canUndo());
        EnableWindow(redoButton_, studio_.canRedo());
#ifdef SOUNDNET_HAS_WASAPI
        EnableWindow(playButton_, !studio_.playing());
#else
        EnableWindow(playButton_, FALSE);
#endif
        EnableWindow(stopButton_, studio_.playing());
        EnableWindow(panicButton_, studio_.playing());
        for (HWND b : {saveButton_, undoButton_, redoButton_, playButton_, stopButton_, panicButton_}) {
            if (b) InvalidateRect(b, nullptr, FALSE);
        }
        invalidateToolbar();
        invalidateStatusBar();
    }

    void setStatus(std::string_view message, bool error = false) {
        refreshTitle();
        statusIsError_ = error;
        statusText_ = wide(message);
        if (statusText_.empty()) statusText_ = error ? L"发生错误" : L"就绪";
        if (status_) SetWindowTextW(status_, statusText_.c_str());
        invalidateStatusBar();
        if (error && IsWindowVisible(window_))
            MessageBoxW(window_, statusText_.c_str(), L"Soundnet", MB_OK | MB_ICONERROR);
    }

    void refreshPalette() {
        if (!palette_) return;
        wchar_t query[256]{};
        GetWindowTextW(search_, query, 256);
        const bool hasQuery = query[0] != 0;
        const auto matches = [&](const std::wstring& value) {
            return !hasQuery || FindStringOrdinal(FIND_FROMSTART, value.data(), int(value.size()), query, -1, TRUE) >= 0;
        };

        std::vector<const tri::NodeSpec*> items;
        for (int type : tri::nodeCatalog()) {
            const auto* spec = tri::nodeSpec(type);
            if (!spec || !spec->visible || !spec->instantiable ||
                spec->environmentRole != tri::EnvironmentRole::None)
                continue;
            // When typing a search query, search across all categories so lookup is immediate.
            if (!hasQuery && categoryFilter_ > 0) {
                const char* filter = kCategoryTabs[size_t(categoryFilter_)].filter;
                const std::string_view cat = spec->category ? spec->category : "";
                if (std::strcmp(filter, "__util__") == 0) {
                    if (cat != "走带与控制" && cat != "工程与 I/O") continue;
                } else if (cat != filter) {
                    continue;
                }
            }
            const std::wstring title = wide(spec->title ? spec->title : spec->key);
            const std::wstring cat = wide(spec->category ? spec->category : "");
            const std::wstring key = wide(spec->key ? spec->key : "");
            if (!matches(title) && !matches(key) && !matches(cat)) continue;
            items.push_back(spec);
        }
        std::stable_sort(items.begin(), items.end(), [](const tri::NodeSpec* a, const tri::NodeSpec* b) {
            return th::categorySortOrder(a->category) < th::categorySortOrder(b->category);
        });

        SendMessageW(palette_, WM_SETREDRAW, FALSE, 0);
        SendMessageW(palette_, LB_RESETCONTENT, 0, 0);
        for (const auto* spec : items) {
            std::wstring label = wide(spec->title ? spec->title : spec->key);
            const LRESULT index = SendMessageW(palette_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
            SendMessageW(palette_, LB_SETITEMDATA, index, static_cast<LPARAM>(spec->type));
        }
        visiblePaletteCount_ = int(items.size());
        SendMessageW(palette_, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(palette_, nullptr, TRUE);
        invalidateSidebarHeader();
    }

    void applyFont(HWND control, HFONT f) const {
        if (control && f) SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(f), TRUE);
    }

    void updateFont() {
        dpi_ = GetDpiForWindow(window_);
        RECT rc{};
        GetClientRect(window_, &rc);
        updateScaleForClient(rc.right - rc.left);

        HFONT prevFont = font_, prevSmall = fontSmall_, prevBold = fontBold_;
        font_ = CreateFontW(-upx(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH,
                            L"Microsoft YaHei UI");
        fontSmall_ = CreateFontW(-upx(11), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                 OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH,
                                 L"Microsoft YaHei UI");
        fontBold_ = CreateFontW(-upx(13), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH,
                                L"Microsoft YaHei UI");

        for (HWND control : {newButton_, openButton_, saveButton_, saveAsButton_, playButton_,
                             stopButton_, panicButton_, undoButton_, redoButton_, fitButton_,
                             deleteButton_, search_, palette_, status_, inspectorTitle_}) {
            applyFont(control, font_);
        }
        for (const auto& field : fields_) {
            applyFont(field.label, fontSmall_);
            applyFont(field.edit, font_);
        }
        if (palette_) SendMessageW(palette_, LB_SETITEMHEIGHT, 0, upx(32));
        if (prevFont) DeleteObject(prevFont);
        if (prevSmall) DeleteObject(prevSmall);
        if (prevBold) DeleteObject(prevBold);
    }

    void applyWindowTheme() {
        const BOOL dark = TRUE;
        DwmSetWindowAttribute(window_, kDwmUseImmersiveDarkMode, &dark, sizeof(dark));
        const COLORREF caption = th::colorRef(th::kBgTitleBar);
        const COLORREF text = th::colorRef(th::kTextPrimary);
        const COLORREF border = th::colorRef(th::kBorderSubtle);
        DwmSetWindowAttribute(window_, kDwmCaptionColor, &caption, sizeof(caption));
        DwmSetWindowAttribute(window_, kDwmTextColor, &text, sizeof(text));
        DwmSetWindowAttribute(window_, kDwmBorderColor, &border, sizeof(border));
    }

    int inspectorRowHeight(const InspectorField& field) const {
        if (field.multiline) return upx(114);
        if (!field.textID.empty()) return upx(60);
        if (field.hasSlider) return upx(58);
        return upx(44);
    }

    void layoutInspector() {
        const auto rect = canvasRect();
        RECT client{};
        GetClientRect(window_, &client);
        const int panelLeft = rect.right;
        const int panelRight = client.right;
        const int pad = upx(12);
        const int x = panelLeft + pad;
        const int innerW = std::max(upx(120), panelRight - panelLeft - pad * 2);

        const auto* item = node(studio_.selected());
        const auto* spec = item && !item->unavailable ? tri::nodeSpec(item->type) : nullptr;
        const bool removable = item && (!spec || spec->environmentRole == tri::EnvironmentRole::None);
        const int headerH = item ? (spec && spec->help && *spec->help ? upx(86) : upx(66)) : upx(52);
        inspectorHeaderRect_ = {panelLeft + pad, rect.top + upx(10), panelRight - pad, rect.top + upx(10) + headerH};

        if (deleteButton_) {
            if (removable) {
                const int bw = upx(66), bh = upx(24);
                MoveWindow(deleteButton_, inspectorHeaderRect_.right - bw - upx(8),
                           inspectorHeaderRect_.top + upx(10), bw, bh, TRUE);
                ShowWindow(deleteButton_, SW_SHOWNA);
            } else {
                ShowWindow(deleteButton_, SW_HIDE);
            }
        }
        ShowWindow(inspectorTitle_, SW_HIDE);

        const int top = inspectorHeaderRect_.bottom + upx(10);
        const int bottom = rect.bottom - upx(10);
        int firstOnLastPage = int(fields_.size());
        int available = bottom - top;
        while (firstOnLastPage > 0) {
            available -= inspectorRowHeight(fields_[size_t(firstOnLastPage - 1)]) + upx(6);
            if (available < 0) break;
            --firstOnLastPage;
        }
        firstField_ = std::clamp(firstField_, 0, firstOnLastPage);
        const bool showScroll = firstOnLastPage > 0;
        ShowWindow(scroll_, showScroll ? SW_SHOWNA : SW_HIDE);
        const int scrollW = showScroll ? upx(14) : 0;
        if (showScroll) {
            MoveWindow(scroll_, panelRight - scrollW - upx(4), top, scrollW, std::max(upx(20), bottom - top), TRUE);
            SetScrollRange(scroll_, SB_CTL, 0, firstOnLastPage, TRUE);
            SetScrollPos(scroll_, SB_CTL, firstField_, TRUE);
        }

        const int cardW = innerW - (showScroll ? scrollW + upx(2) : 0);
        int y = top;
        for (int i = 0; i < int(fields_.size()); ++i) {
            auto& field = fields_[size_t(i)];
            const int rowH = inspectorRowHeight(field);
            const bool visible = i >= firstField_ && y + rowH <= bottom;
            field.visible = visible;
            if (visible) {
                field.cardRect = {x, y, x + cardW, y + rowH};
                const int cardPad = upx(10);
                if (!field.textID.empty()) {
                    const int editTop = y + upx(26);
                    const int editH = field.multiline ? (rowH - upx(34)) : upx(24);
                    field.editFrame = {x + cardPad, editTop, x + cardW - cardPad, editTop + editH};
                    field.sliderRect = {};
                    MoveWindow(field.edit, field.editFrame.left + upx(4), field.editFrame.top + upx(3),
                               std::max(upx(30), int(field.editFrame.right - field.editFrame.left) - upx(8)),
                               std::max(upx(16), editH - upx(6)), TRUE);
                } else if (field.choices) {
                    const int comboW = std::min(upx(126), cardW * 48 / 100);
                    const int comboX = x + cardW - cardPad - comboW;
                    const int comboY = y + (rowH - upx(24)) / 2;
                    field.editFrame = {comboX, comboY, comboX + comboW, comboY + upx(24)};
                    field.sliderRect = {};
                    MoveWindow(field.edit, comboX, comboY, comboW, upx(220), TRUE);
                    SendMessageW(field.edit, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), upx(20));
                    SendMessageW(field.edit, CB_SETITEMHEIGHT, 0, upx(22));
                } else {
                    const int editW = std::min(upx(96), cardW * 38 / 100);
                    const int editX = x + cardW - cardPad - editW;
                    const int editY = y + upx(7);
                    const int editH = upx(24);
                    field.editFrame = {editX, editY, editX + editW, editY + editH};
                    MoveWindow(field.edit, editX + upx(4), editY + upx(3),
                               std::max(upx(24), editW - upx(8)), editH - upx(6), TRUE);
                    if (field.hasSlider) {
                        field.sliderRect = {x + cardPad, y + upx(38), x + cardW - cardPad, y + rowH - upx(6)};
                    } else {
                        field.sliderRect = {};
                    }
                }
            } else {
                field.cardRect = {};
                field.editFrame = {};
                field.sliderRect = {};
            }
            ShowWindow(field.label, SW_HIDE);
            ShowWindow(field.edit, visible ? SW_SHOWNA : SW_HIDE);
            if (i >= firstField_) y += rowH + upx(6);
        }
        invalidateInspector();
    }

    void addField(const std::wstring& title, const std::wstring& unit, InspectorField field, bool readOnly = false) {
        field.title = title;
        field.unit = unit;
        field.readOnly = readOnly;
        field.label = CreateWindowW(L"STATIC", title.c_str(), WS_CHILD | SS_LEFT | SS_ENDELLIPSIS | SS_NOPREFIX,
                                    0, 0, 0, 0, window_, nullptr, instance_, nullptr);
        DWORD style = WS_CHILD | WS_TABSTOP;
        if (field.choices) {
            style |= CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL;
        } else {
            style |= field.multiline ? (ES_MULTILINE | ES_AUTOVSCROLL | WS_VSCROLL | ES_WANTRETURN)
                                     : (ES_AUTOHSCROLL | (field.textID.empty() ? ES_RIGHT : ES_LEFT));
            if (readOnly) style |= ES_READONLY;
        }
        field.edit = CreateWindowExW(0, field.choices ? L"COMBOBOX" : L"EDIT", field.initial.c_str(), style,
                                     0, 0, 0, 0, window_, HMENU(INT_PTR(kFieldStart + fields_.size())),
                                     instance_, nullptr);
        applyFont(field.label, fontSmall_);
        applyFont(field.edit, font_);
        if (field.choices) {
            SetWindowTheme(field.edit, L"DarkMode_CFD", nullptr);
            const auto* param = tri::paramSpec(field.parameter);
            const auto* item = node(studio_.selected());
            for (int i = 0; i < param->optionCount; ++i) {
                const auto option = item ? localizedText(item->type, param->options[i]) : wide(param->options[i]);
                SendMessageW(field.edit, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(option.c_str()));
            }
            SendMessageW(field.edit, CB_SETCURSEL, int(tri::graphParamValue(*item, field.parameter)), 0);
        } else {
            SetWindowTheme(field.edit, L"DarkMode_Explorer", nullptr);
            SendMessageW(field.edit, EM_SETLIMITTEXT, field.textID.empty() ? 96 : 256 * 1024, 0);
        }
        fields_.push_back(std::move(field));
    }

    void refreshInspector() {
        draggingSlider_ = -1;
        auto previous = std::move(fields_);
        fields_.clear();
        for (const auto& field : previous) {
            DestroyWindow(field.label);
            DestroyWindow(field.edit);
        }
        firstField_ = 0;
        const auto* item = node(studio_.selected());
        const auto* spec = item && !item->unavailable ? tri::nodeSpec(item->type) : nullptr;
        const auto title = spec ? wide(spec->title) : item ? (L"不可用 · " + wide(item->key)) : L"选择节点以编辑参数";
        SetWindowTextW(inspectorTitle_, title.c_str());

        if (spec) {
            for (int id : spec->params) {
                const auto* param = tri::nodeParamSpec(item->type, id);
                if (!param || !param->info || param->hidden || id == spec->triggerParameter) continue;
                const auto& info = *param->info;
                InspectorField field;
                field.parameter = id;
                field.choices = param->options && param->optionCount;
                field.discrete = param->discrete;
                field.minVal = double(info.min);
                field.maxVal = double(info.max);
                field.currentVal = double(tri::graphParamValue(*item, id));
                field.initial = formatFullNumber(field.currentVal);
                const bool readOnly = info.min == info.max;
                field.hasSlider = !field.choices && !readOnly &&
                                  std::isfinite(field.minVal) && std::isfinite(field.maxVal) &&
                                  field.maxVal > field.minVal;
                auto label = localizedText(item->type, info.name ? info.name : param->key);
                auto unit = (info.unit && *info.unit) ? wide(info.unit) : std::wstring{};
                addField(label, unit, std::move(field), readOnly);
            }
            for (const auto& text : spec->texts) {
                if (text.hidden) continue;
                InspectorField field;
                field.textID = text.id;
                field.multiline = text.multiline;
                const auto found = item->texts.find(text.id);
                auto value = found != item->texts.end() ? found->second
                                                        : std::string(text.defaultValue ? text.defaultValue : "");
                const auto display = wide(value);
                if (field.multiline) {
                    field.initial.reserve(display.size());
                    for (wchar_t ch : display) {
                        if (ch == L'\n' && (field.initial.empty() || field.initial.back() != L'\r'))
                            field.initial.push_back(L'\r');
                        field.initial.push_back(ch);
                    }
                } else {
                    field.initial = display;
                }
                const bool fixedPath = !studio_.path().empty() &&
                                       spec->environmentRole == tri::EnvironmentRole::ProjectSettings &&
                                       field.textID == "project.folder";
                auto label = localizedText(item->type, text.label ? text.label : text.id);
                addField(label, {}, std::move(field), text.readOnly || fixedPath);
            }
        }
        layoutInspector();
    }

    bool commitField(HWND control) {
        for (auto& field : fields_) if (field.edit == control) {
            const auto selected = studio_.selected();
            std::string why;
            if (field.choices) {
                const auto index = SendMessageW(control, CB_GETCURSEL, 0, 0);
                if (index == CB_ERR) return false;
                if (!studio_.setParameter(selected, field.parameter, float(index), why)) {
                    SendMessageW(control, CB_SETCURSEL, int(tri::graphParamValue(*node(selected), field.parameter)), 0);
                } else {
                    field.currentVal = double(index);
                }
            } else {
                if (!SendMessageW(control, EM_GETMODIFY, 0, 0)) return true;
                std::wstring value(GetWindowTextLengthW(control) + 1, L'\0');
                value.resize(GetWindowTextW(control, value.data(), int(value.size())));
                if (value == field.initial) return true;
                if (!field.textID.empty()) {
                    auto text = narrow(value);
                    if (text.empty() && !value.empty()) why = "文本包含无效字符。";
                    else {
                        if (field.multiline) text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
                        studio_.setText(selected, field.textID, text, why);
                    }
                } else {
                    wchar_t* end = nullptr;
                    const double number = wcstod(value.c_str(), &end);
                    const bool parsed = end != value.c_str();
                    while (*end && std::iswspace(*end)) ++end;
                    if (!parsed || *end || !std::isfinite(number) ||
                        std::abs(number) > std::numeric_limits<float>::max()) {
                        why = "请输入完整有效的数字。";
                    } else if (studio_.setParameter(selected, field.parameter, float(number), why)) {
                        field.currentVal = number;
                    }
                }
                if (!why.empty()) SetWindowTextW(control, field.initial.c_str());
                else field.initial = std::move(value);
                SendMessageW(control, EM_SETMODIFY, FALSE, 0);
            }
            if (!why.empty()) {
                setStatus(why + "  已还原。");
                MessageBeep(MB_ICONWARNING);
                return false;
            }
            setStatus("参数已更新");
            invalidateCanvas();
            invalidateInspector();
            return true;
        }
        return true;
    }

    void updateSliderAt(int fieldIndex, LONG mouseX) {
        if (fieldIndex < 0 || fieldIndex >= int(fields_.size())) return;
        auto& field = fields_[size_t(fieldIndex)];
        if (!field.hasSlider) return;
        const double trackW = std::max(1.0, double(field.sliderRect.right - field.sliderRect.left));
        const double t = std::clamp(double(mouseX - field.sliderRect.left) / trackW, 0.0, 1.0);
        double value = field.minVal + (field.maxVal - field.minVal) * t;
        if (field.discrete) {
            value = std::round(value);
        } else {
            const double span = field.maxVal - field.minVal;
            const double step = span >= 100.0 ? 1.0 : span >= 10.0 ? 0.1 : span >= 1.0 ? 0.01 : 0.001;
            value = std::round(value / step) * step;
        }
        value = std::clamp(value, field.minVal, field.maxVal);
        if (std::abs(value - field.currentVal) < 1e-6) return;
        std::string why;
        if (studio_.setParameter(studio_.selected(), field.parameter, float(value), why)) {
            field.currentVal = value;
            field.initial = formatFullNumber(value);
            SetWindowTextW(field.edit, field.initial.c_str());
            SendMessageW(field.edit, EM_SETMODIFY, FALSE, 0);
            refreshTitle();
            invalidateCanvas();
            InvalidateRect(window_, &field.cardRect, FALSE);
        }
    }

    void select(tri::InstanceID id) {
        if (studio_.selected() == id) return;
        studio_.select(id);
        refreshInspector();
        invalidateCanvas();
    }

    // -----------------------------------------------------------------------
    // GDI+ Painting: Canvas (4-stage zones, cables, satin cards, floating HUD)
    // -----------------------------------------------------------------------
    void drawCanvasZones(Gdiplus::Graphics& g, const RECT& rect, const soundnet::canvas::Zones& zones) {
        const float left = float(rect.left), top = float(rect.top);
        const float w = float(rect.right - rect.left), h = float(rect.bottom - rect.top);
        if (w <= 1.0f || h <= 1.0f) return;

        if (zones.empty) {
            Gdiplus::LinearGradientBrush bg(
                Gdiplus::PointF(left, top), Gdiplus::PointF(left, top + h),
                th::gdip(th::blend(th::kBgCanvas, th::kSignalClock, 0.14)),
                th::gdip(th::kBgCanvasDeep));
            g.FillRectangle(&bg, left, top, w, h);
            return;
        }

        // Build a single seamless full-width multi-stop gradient across all occupied stage bands.
        auto worldXToNorm = [&](double wx) -> float {
            const float sx = float(rect.left + upx(20)) + float((wx + panX_) * scale());
            return std::clamp((sx - left) / w, 0.0f, 1.0f);
        };

        std::vector<int> occupied;
        for (int i = 0; i < soundnet::canvas::stageCount; ++i) {
            if (zones.bands[size_t(i)].occupied) occupied.push_back(i);
        }

        if (occupied.size() == 1) {
            Gdiplus::SolidBrush solid(th::gdip(th::kStageBandBase[size_t(occupied.front())]));
            g.FillRectangle(&solid, left, top, w, h);
        } else {
            std::vector<Gdiplus::Color> colors;
            std::vector<Gdiplus::REAL> positions;
            const float halfBlend = std::clamp(float(upx(42)) / w, 0.025f, 0.085f);

            auto pushStop = [&](float pos, Gdiplus::Color col) {
                pos = std::clamp(pos, 0.0f, 1.0f);
                if (!positions.empty() && pos <= positions.back() + 0.0005f) {
                    if (pos < positions.back()) return;
                    positions.back() = pos;
                    colors.back() = col;
                    return;
                }
                positions.push_back(pos);
                colors.push_back(col);
            };

            pushStop(0.0f, th::gdip(th::kStageBandBase[size_t(occupied.front())]));
            for (size_t k = 1; k < occupied.size(); ++k) {
                const int prevStage = occupied[k - 1];
                const int currStage = occupied[k];
                const float seam = worldXToNorm(zones.bands[size_t(currStage)].left);
                const float s0 = std::max(positions.back() + 0.002f, seam - halfBlend);
                const float s1 = std::min(0.998f, seam + halfBlend);
                if (s0 < s1) {
                    pushStop(s0, th::gdip(th::kStageBandBase[size_t(prevStage)]));
                    pushStop(s1, th::gdip(th::kStageBandBase[size_t(currStage)]));
                } else {
                    pushStop(seam, th::gdip(th::kStageBandBase[size_t(currStage)]));
                }
            }
            pushStop(1.0f, th::gdip(th::kStageBandBase[size_t(occupied.back())]));

            if (positions.size() >= 2) {
                Gdiplus::LinearGradientBrush stageBrush(
                    Gdiplus::PointF(left, top), Gdiplus::PointF(left + w, top),
                    colors.front(), colors.back());
                stageBrush.SetInterpolationColors(colors.data(), positions.data(), int(positions.size()));
                g.FillRectangle(&stageBrush, left, top, w, h);
            }
        }

        // Studio overhead atmospheric lighting (cool silver-mist upper band -> warm grounded lower band)
        Gdiplus::Color atmosColors[3] = {
            th::gdip(th::kSignalMistLight, 50),
            th::gdip(th::kHighlightSheen, 14),
            th::gdip(th::kShadowDeep, 68)
        };
        Gdiplus::REAL atmosPos[3] = {0.0f, 0.30f, 1.0f};
        Gdiplus::LinearGradientBrush atmos(
            Gdiplus::PointF(left, top), Gdiplus::PointF(left, top + h),
            atmosColors[0], atmosColors[2]);
        atmos.SetInterpolationColors(atmosColors, atmosPos, 3);
        g.FillRectangle(&atmos, left, top, w, h);
    }

    void drawZoneHeaders(Gdiplus::Graphics& g, const RECT& rect, const soundnet::canvas::Zones& zones) {
        const float left = float(rect.left), top = float(rect.top);
        const float w = float(rect.right - rect.left);
        const float hh = float(upx(kZoneHeaderDp));

        Gdiplus::SolidBrush headerBg(th::gdip(th::kBgTransportWell, 165));
        g.FillRectangle(&headerBg, left, top, w, hh);
        Gdiplus::Pen bottomLine(th::gdip(th::kBorderMuted, 85), 1.0f);
        g.DrawLine(&bottomLine, left, top + hh, left + w, top + hh);

        if (zones.empty) {
            Gdiplus::FontFamily fam(L"Microsoft YaHei UI");
            Gdiplus::Font f(&fam, float(upx(11)), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            Gdiplus::SolidBrush brush(th::gdip(th::kTextMuted, 175));
            Gdiplus::StringFormat sf;
            sf.SetAlignment(Gdiplus::StringAlignmentCenter);
            sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            g.DrawString(L"双击左侧节点库以构建音频与音符信号流", -1, &f,
                         Gdiplus::RectF(left, top, w, hh), &sf, &brush);
            return;
        }

        auto worldXToScreen = [&](double wx) -> float {
            return float(rect.left + upx(20)) + float((wx + panX_) * scale());
        };
        int firstStage = -1, lastStage = -1;
        for (int i = 0; i < soundnet::canvas::stageCount; ++i) {
            if (!zones.bands[size_t(i)].occupied) continue;
            if (firstStage < 0) firstStage = i;
            lastStage = i;
        }

        Gdiplus::FontFamily fam(L"Microsoft YaHei UI");
        Gdiplus::Font f(&fam, float(upx(11)), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::StringFormat sf;
        sf.SetAlignment(Gdiplus::StringAlignmentCenter);
        sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sf.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
        sf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

        for (int i = 0; i < soundnet::canvas::stageCount; ++i) {
            const auto& band = zones.bands[size_t(i)];
            if (!band.occupied) continue;
            const float x0 = (i == firstStage) ? left : std::clamp(worldXToScreen(band.left), left, left + w);
            const float x1 = (i == lastStage) ? (left + w) : std::clamp(worldXToScreen(band.right), left, left + w);
            if (x1 - x0 < float(upx(42))) continue;

            // Delicate top accent line centered in band
            const float barW = std::min(float(upx(54)), (x1 - x0) * 0.45f);
            const float mid = (x0 + x1) * 0.5f;
            Gdiplus::SolidBrush accentBrush(th::gdip(th::kStageAccent[size_t(i)], 215));
            g.FillRectangle(&accentBrush, mid - barW * 0.5f, top, barW, 2.0f);

            Gdiplus::SolidBrush textBrush(th::gdip(th::kStageAccent[size_t(i)], 235));
            g.DrawString(th::kStageTitle[size_t(i)], -1, &f,
                         Gdiplus::RectF(x0 + 4.0f, top + 2.0f, (x1 - x0) - 8.0f, hh - 2.0f),
                         &sf, &textBrush);

            if (i != firstStage) {
                Gdiplus::Pen sep(th::gdip(th::kBorderMuted, 55), 1.0f);
                g.DrawLine(&sep, x0, top + 6.0f, x0, top + hh - 6.0f);
            }
        }
    }

    void drawCable(Gdiplus::Graphics& g, POINT a, POINT b, th::Rgb tint, bool dashed) {
        const float gap = float(b.x - a.x);
        const float dy = std::abs(float(b.y - a.y));
        const float bend = gap >= 0.0f
            ? std::clamp(gap * 0.48f + std::min(float(scaled(46)), dy * 0.14f),
                         float(scaled(26)), float(scaled(190)))
            : std::clamp(-gap * 0.36f + dy * 0.34f + float(scaled(42)),
                         float(scaled(44)), float(scaled(220)));

        Gdiplus::PointF p0(float(a.x), float(a.y));
        Gdiplus::PointF p1(float(a.x) + bend, float(a.y));
        Gdiplus::PointF p2(float(b.x) - bend, float(b.y));
        Gdiplus::PointF p3(float(b.x), float(b.y));
        const float sc = std::clamp(float(scale()), 0.55f, 1.8f);

        if (!dashed) {
            // Soft shadow under cable
            Gdiplus::Pen shadowPen(th::gdip(th::kShadowDeep, 145), 4.4f * sc);
            shadowPen.SetStartCap(Gdiplus::LineCapRound);
            shadowPen.SetEndCap(Gdiplus::LineCapRound);
            g.DrawBezier(&shadowPen, p0.X, p0.Y + 1.5f * sc, p1.X, p1.Y + 1.5f * sc,
                         p2.X, p2.Y + 1.5f * sc, p3.X, p3.Y + 1.5f * sc);

            // Subtle chromatic aura
            Gdiplus::Pen glowPen(th::gdip(tint, 52), 5.2f * sc);
            glowPen.SetStartCap(Gdiplus::LineCapRound);
            glowPen.SetEndCap(Gdiplus::LineCapRound);
            g.DrawBezier(&glowPen, p0, p1, p2, p3);
        }

        Gdiplus::Pen corePen(th::gdip(tint, dashed ? 220 : 240), (dashed ? 2.2f : 2.15f) * sc);
        corePen.SetStartCap(Gdiplus::LineCapRound);
        corePen.SetEndCap(Gdiplus::LineCapRound);
        if (dashed) {
            const Gdiplus::REAL pattern[2] = {4.0f, 3.0f};
            corePen.SetDashPattern(pattern, 2);
        }
        g.DrawBezier(&corePen, p0, p1, p2, p3);

        if (!dashed) {
            Gdiplus::Pen sheenPen(th::gdip(th::kTextBright, 48), 0.75f * sc);
            g.DrawBezier(&sheenPen, p0.X, p0.Y - 0.4f, p1.X, p1.Y - 0.4f,
                         p2.X, p2.Y - 0.4f, p3.X, p3.Y - 0.4f);
        }
    }

    void drawMiniWaveform(Gdiplus::Graphics& g, float x, float y, float w, float h, int kind, th::Rgb tint) {
        constexpr int kSteps = 28;
        Gdiplus::PointF pts[kSteps + 1];
        for (int i = 0; i <= kSteps; ++i) {
            const float u = float(i) / float(kSteps);
            const float phase = std::fmod(u * 2.0f + 0.04f, 1.0f);
            float amp = 0.0f;
            if (kind == 0) amp = std::sin(6.2831853f * phase);
            else if (kind == 1) amp = phase < 0.5f ? 0.85f : -0.85f;
            else if (kind == 2) amp = phase * 1.7f - 0.85f;
            else amp = 0.9f * (1.0f - 4.0f * std::abs(phase - 0.5f));
            pts[i] = Gdiplus::PointF(x + u * w, y + h * 0.5f - amp * h * 0.42f);
        }
        Gdiplus::Pen p(th::gdip(tint, 215), 1.3f);
        p.SetLineJoin(Gdiplus::LineJoinRound);
        g.DrawLines(&p, pts, kSteps + 1);
    }

    void drawCanvas(Gdiplus::Graphics& g, const RECT& rect) {
        const auto saved = g.Save();
        g.SetClip(Gdiplus::Rect(rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top));
        g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

        // Compute dynamic 4-stage zones from actual graph nodes
        soundnet::canvas::Extents extents{};
        for (const auto& item : studio_.graph().nodes) {
            if (item.unavailable) continue;
            const auto stage = th::canvasStage(item.type);
            if (stage != soundnet::canvas::Stage::Free) {
                extents[size_t(stage)].add(double(item.x) + kCardWidth * 0.5);
            }
        }
        const auto zones = soundnet::canvas::makeZones(extents);
        drawCanvasZones(g, rect, zones);

        // Architectural dot + hairline grid
        const int minorStep = std::max(upx(16), scaled(24));
        const int majorStep = minorStep * 4;
        const POINT origin = worldToScreen(0, 0);
        const int startX = rect.left + ((origin.x - rect.left) % minorStep + minorStep) % minorStep;
        const int startY = rect.top + ((origin.y - rect.top) % minorStep + minorStep) % minorStep;
        Gdiplus::Pen minorPen(th::gdip(th::kTextSubtle, 16), 1.0f);
        Gdiplus::Pen majorPen(th::gdip(th::kTextMuted, 28), 1.0f);
        for (int x = startX; x < rect.right; x += minorStep) {
            const bool isMajor = ((x - origin.x) % majorStep) == 0;
            g.DrawLine(isMajor ? &majorPen : &minorPen, float(x), float(rect.top), float(x), float(rect.bottom));
        }
        for (int y = startY; y < rect.bottom; y += minorStep) {
            const bool isMajor = ((y - origin.y) % majorStep) == 0;
            g.DrawLine(isMajor ? &majorPen : &minorPen, float(rect.left), float(y), float(rect.right), float(y));
        }

        // Index nodes and connected sockets for O(E) rendering
        std::map<tri::InstanceID, const tri::GraphNode*> byId;
        for (const auto& item : studio_.graph().nodes) byId.emplace(item.id, &item);
        std::set<std::pair<tri::InstanceID, std::string>> connectedIn, connectedOut;

        for (const auto& edge : studio_.graph().edges) {
            const auto srcIt = byId.find(edge.source);
            const auto dstIt = byId.find(edge.target);
            if (srcIt == byId.end() || dstIt == byId.end()) continue;
            const auto* srcNode = srcIt->second;
            const auto* dstNode = dstIt->second;
            const auto* srcPort = tri::nodePort(srcNode->type, false, size_t(std::max(0, edge.sourcePort)));
            const auto* dstPort = tri::nodePort(dstNode->type, true, size_t(std::max(0, edge.port)));
            if (srcPort) connectedOut.emplace(srcNode->id, srcPort->id);
            if (dstPort) connectedIn.emplace(dstNode->id, dstPort->id);
            const POINT a = portPoint(*srcNode, false, edge.sourcePort);
            const POINT b = portPoint(*dstNode, true, edge.port);
            const tri::Signal sig = srcPort ? srcPort->signal : (dstPort ? dstPort->signal : tri::Signal::Audio);
            drawCable(g, a, b, th::signalColor(sig), false);
        }

        // Active dragging cable preview
        if (cableStart_) {
            if (const auto* srcNode = node(cableStart_.node)) {
                const POINT a = portPoint(*srcNode, !cableStart_.output, cableStart_.id);
                POINT b = mouse_;
                if (hoverPort_ && hoverPort_.output != cableStart_.output && hoverPort_.node != cableStart_.node) {
                    if (const auto* targetNode = node(hoverPort_.node))
                        b = portPoint(*targetNode, !hoverPort_.output, hoverPort_.id);
                }
                const int pIdx = tri::nodePortIndex(srcNode->type, !cableStart_.output, cableStart_.id.c_str());
                const auto* pSpec = pIdx >= 0 ? tri::nodePort(srcNode->type, !cableStart_.output, size_t(pIdx)) : nullptr;
                const th::Rgb tint = pSpec ? th::signalColor(pSpec->signal) : th::kAccentBright;
                drawCable(g, cableStart_.output ? a : b, cableStart_.output ? b : a, tint, true);
            }
        }

        // Fonts for node cards
        Gdiplus::FontFamily fam(L"Microsoft YaHei UI");
        const float titleSize = std::max(8.5f, float(scaled(13)));
        const float idSize = std::max(7.5f, float(scaled(10)));
        const float portSize = std::max(7.5f, float(scaled(11)));
        const float paramSize = std::max(7.0f, float(scaled(10)));
        Gdiplus::Font titleFont(&fam, titleSize, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font idFont(&fam, idSize, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font portFont(&fam, portSize, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font paramFont(&fam, paramSize, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font paramValFont(&fam, paramSize, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);

        Gdiplus::StringFormat sfLeft, sfRight;
        sfLeft.SetAlignment(Gdiplus::StringAlignmentNear);
        sfLeft.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sfLeft.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
        sfLeft.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
        sfRight.SetAlignment(Gdiplus::StringAlignmentFar);
        sfRight.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sfRight.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
        sfRight.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

        const float radius = std::max(4.0f, float(scaled(8)));
        const float sc = float(scale());

        for (const auto& item : studio_.graph().nodes) {
            const auto* spec = item.unavailable ? nullptr : tri::nodeSpec(item.type);
            const RECT box = nodeRect(item);
            RECT clip = box;
            InflateRect(&clip, scaled(12), scaled(12));
            if (!IntersectRect(&clip, &clip, &rect)) continue;

            const float bx = float(box.left), by = float(box.top);
            const float bw = float(box.right - box.left), bh = float(box.bottom - box.top);
            const bool active = item.id == studio_.selected();
            const bool hovered = item.id == hoverNode_;
            const th::Rgb accent = th::nodeAccent(spec);

            // Soft 2-pass elevation drop shadow for clear foreground-to-background separation
            Gdiplus::SolidBrush shFar(th::gdip(th::kShadowDeep, 78));
            th::fillRoundedRect(g, bx - 1.5f, by + 5.5f * sc, bw + 3.0f, bh + 1.5f, radius + 1.5f, shFar);
            Gdiplus::SolidBrush shNear(th::gdip(th::kShadowDeep, 145));
            th::fillRoundedRect(g, bx, by + 2.2f * sc, bw, bh, radius, shNear);

            // Selection warm aura glow
            if (active) {
                Gdiplus::Pen glow(th::gdip(th::kAccentPrimary, 95), std::max(3.5f, 5.0f * sc));
                th::strokeRoundedRect(g, bx - 1.0f, by - 1.0f, bw + 2.0f, bh + 2.0f, radius + 1.5f, glow);
            }

            // Card satin body gradient
            const th::Rgb bodyTop = !spec ? th::kCardMissingTop : (active ? th::kCardSelectedTop : th::kCardTop);
            const th::Rgb bodyBot = !spec ? th::kCardMissingBot : (active ? th::kCardSelectedBot : th::kCardBottom);
            Gdiplus::LinearGradientBrush bodyBrush(
                Gdiplus::PointF(bx, by), Gdiplus::PointF(bx, by + bh),
                th::gdip(bodyTop), th::gdip(bodyBot));
            th::fillRoundedRect(g, bx, by, bw, bh, radius, bodyBrush);

            // Card header surface clipped inside rounded top
            const float hh = float(scaled(kCardHeaderH));
            {
                Gdiplus::GraphicsPath headerPath;
                th::addTopRoundedRect(headerPath, bx, by, bw, hh, radius);
                const th::Rgb headTop = active ? th::blend(th::kBgSurface, accent, 0.16)
                                               : th::blend(th::kCardHeader, accent, 0.08);
                Gdiplus::SolidBrush headBrush(th::gdip(headTop));
                g.FillPath(&headBrush, &headerPath);

                // Top 2.5px stage accent stripe clipped to top rounded cap
                const auto st = g.Save();
                g.SetClip(&headerPath, Gdiplus::CombineModeIntersect);
                Gdiplus::SolidBrush stripe(th::gdip(accent, active ? 255 : 210));
                g.FillRectangle(&stripe, bx, by, bw, std::max(2.0f, 3.0f * sc));
                g.Restore(st);
            }

            // Subtle top specular bevel catch-light on brushed pewter card
            Gdiplus::Pen topRim(th::gdip(th::kHighlightSheen, active ? 72 : 48), 1.0f);
            g.DrawLine(&topRim, bx + radius, by + 3.2f * sc, bx + bw - radius, by + 3.2f * sc);

            // Header bottom hairline
            Gdiplus::Pen headerRule(th::gdip(th::kBorderMuted, 110), 1.0f);
            g.DrawLine(&headerRule, bx + 1.0f, by + hh, bx + bw - 1.0f, by + hh);

            // Outer metallic bevel border
            const th::Rgb borderCol = active ? th::kAccentBright
                                             : (hovered ? th::kHighlightSheen : th::kBorderMetal);
            Gdiplus::Pen cardPen(th::gdip(borderCol, active ? 250 : 175), active ? std::max(1.5f, 1.8f * sc) : 1.0f);
            th::strokeRoundedRect(g, bx + 0.5f, by + 0.5f, bw - 1.0f, bh - 1.0f, radius, cardPen);

            // Title & #ID
            const std::wstring titleText = spec ? wide(spec->title ? spec->title : spec->key)
                                                : (L"不可用 · " + wide(item.key));
            const std::wstring idText = L"#" + std::to_wstring(item.id);
            const float padX = float(scaled(10));
            const float idW = float(scaled(34));
            Gdiplus::SolidBrush titleBrush(th::gdip(spec ? th::kTextBright : th::kSignalDanger));
            g.DrawString(titleText.c_str(), -1, &titleFont,
                         Gdiplus::RectF(bx + padX, by + float(scaled(3)), bw - padX * 2.0f - idW, hh - float(scaled(3))),
                         &sfLeft, &titleBrush);
            Gdiplus::SolidBrush idBrush(th::gdip(th::kTextSubtle, 200));
            g.DrawString(idText.c_str(), -1, &idFont,
                         Gdiplus::RectF(bx + bw - padX - idW, by + float(scaled(3)), idW, hh - float(scaled(3))),
                         &sfRight, &idBrush);

            if (!spec) continue;

            // Ports & machined sockets
            const int portCount = std::max(1, std::max(int(spec->inputs.size()), int(spec->outputs.size())));
            for (bool input : {true, false}) {
                const auto& ports = input ? spec->inputs : spec->outputs;
                for (size_t i = 0; i < ports.size(); ++i) {
                    const POINT p = portPoint(item, input, int(i));
                    const th::Rgb sigCol = th::signalColor(ports[i].signal);
                    const bool used = input ? (connectedIn.count({item.id, ports[i].id}) > 0)
                                            : (connectedOut.count({item.id, ports[i].id}) > 0);
                    const bool isHover = hoverPort_.node == item.id && hoverPort_.output == !input &&
                                         hoverPort_.id == ports[i].id;

                    const float pr = std::max(3.5f, float(scaled(5)));
                    if (isHover) {
                        Gdiplus::SolidBrush halo(th::gdip(th::kAccentBright, 80));
                        g.FillEllipse(&halo, float(p.x) - pr * 1.9f, float(p.y) - pr * 1.9f, pr * 3.8f, pr * 3.8f);
                    }
                    // Outer dark collar
                    Gdiplus::SolidBrush collar(th::gdip(th::kBgTransportWell));
                    g.FillEllipse(&collar, float(p.x) - pr - 1.5f, float(p.y) - pr - 1.5f,
                                  (pr + 1.5f) * 2.0f, (pr + 1.5f) * 2.0f);
                    // Socket body
                    Gdiplus::SolidBrush centerBrush(th::gdip(used ? sigCol : th::kCardBottom));
                    g.FillEllipse(&centerBrush, float(p.x) - pr, float(p.y) - pr, pr * 2.0f, pr * 2.0f);
                    Gdiplus::Pen rimPen(th::gdip(isHover ? th::kTextBright : sigCol), std::max(1.2f, 1.5f * sc));
                    g.DrawEllipse(&rimPen, float(p.x) - pr, float(p.y) - pr, pr * 2.0f, pr * 2.0f);

                    // Port label
                    float lx = bx + padX;
                    float lw = bw - padX * 2.0f;
                    const bool oppositeExists = input ? (i < spec->outputs.size()) : (i < spec->inputs.size());
                    if (oppositeExists) {
                        lw = bw * 0.5f - padX - float(scaled(2));
                        if (!input) lx = bx + bw * 0.5f + float(scaled(2));
                    }
                    Gdiplus::SolidBrush labelBrush(th::gdip(used ? th::kTextPrimary : th::kTextMuted));
                    const std::wstring portName = localizedText(item.type, ports[i].label ? ports[i].label : ports[i].id);
                    g.DrawString(portName.c_str(), -1, &portFont,
                                 Gdiplus::RectF(lx, float(p.y) - float(scaled(10)), lw, float(scaled(20))),
                                 input ? &sfLeft : &sfRight, &labelBrush);
                }
            }

            // Parameter preview rows (matches SDK 2 card preview contract)
            const auto previews = cardPreviews(item, studio_.playing());
            if (!previews.empty() && scale() >= 0.42) {
                const float divY = by + hh + float(scaled(portCount * kPortRowH + 8));
                Gdiplus::Pen divPen(th::gdip(th::kBorderMuted, 75), 1.0f);
                g.DrawLine(&divPen, bx + padX, divY, bx + bw - padX, divY);

                float py = divY + float(scaled(5));
                const float rowH = float(scaled(kPreviewRowH));
                for (const auto& row : previews) {
                    if (spec->environmentRole == tri::EnvironmentRole::Timecode) {
                        const th::Rgb dotCol = studio_.playing() ? th::kSignalOk : th::kTextSubtle;
                        const float dr = std::max(2.5f, 3.3f * sc);
                        Gdiplus::SolidBrush db(th::gdip(dotCol));
                        g.FillEllipse(&db, bx + padX, py + rowH * 0.5f - dr, dr * 2.0f, dr * 2.0f);
                        Gdiplus::SolidBrush tb(th::gdip(dotCol));
                        g.DrawString(row.value.c_str(), -1, &paramValFont,
                                     Gdiplus::RectF(bx + padX + dr * 2.8f + 2.0f, py, bw - padX * 2.0f, rowH),
                                     &sfLeft, &tb);
                    } else {
                        const float valW = bw * 0.48f - padX;
                        const float nameW = bw - padX * 2.0f - valW - float(scaled(4));
                        Gdiplus::SolidBrush nb(th::gdip(th::kTextMuted));
                        g.DrawString(row.name.c_str(), -1, &paramFont,
                                     Gdiplus::RectF(bx + padX, py, nameW, rowH), &sfLeft, &nb);

                        float valueRight = bx + bw - padX;
                        if (row.waveformKind >= 0 && scale() >= 0.65) {
                            const float ww = float(scaled(26)), wh = float(scaled(10));
                            drawMiniWaveform(g, valueRight - ww, py + (rowH - wh) * 0.5f, ww, wh,
                                             row.waveformKind, th::kAccentSecondary);
                            valueRight -= ww + float(scaled(6));
                        }
                        Gdiplus::SolidBrush vb(th::gdip(th::kTextPrimary));
                        g.DrawString(row.value.c_str(), -1, &paramValFont,
                                     Gdiplus::RectF(bx + padX + nameW, py, std::max(10.0f, valueRight - (bx + padX + nameW)), rowH),
                                     &sfRight, &vb);
                    }
                    py += rowH;
                }
            }
        }

        // Top zone titles bar drawn cleanly over scrolling canvas
        drawZoneHeaders(g, rect, zones);

        // Subtle recessed patchbay inner bevel shadows cast by surrounding studio panels
        const float bevel = float(upx(12));
        const float canvasTop = float(rect.top + upx(kZoneHeaderDp));
        const float canvasH = std::max(1.0f, float(rect.bottom) - canvasTop);
        {
            Gdiplus::LinearGradientBrush topSh(
                Gdiplus::PointF(float(rect.left), canvasTop),
                Gdiplus::PointF(float(rect.left), canvasTop + bevel),
                th::gdip(th::kShadowDeep, 92), th::gdip(th::kShadowDeep, 0));
            g.FillRectangle(&topSh, float(rect.left), canvasTop, float(rect.right - rect.left), bevel);

            Gdiplus::LinearGradientBrush leftSh(
                Gdiplus::PointF(float(rect.left), canvasTop),
                Gdiplus::PointF(float(rect.left) + bevel, canvasTop),
                th::gdip(th::kShadowDeep, 88), th::gdip(th::kShadowDeep, 0));
            g.FillRectangle(&leftSh, float(rect.left), canvasTop, bevel, canvasH);

            Gdiplus::LinearGradientBrush rightSh(
                Gdiplus::PointF(float(rect.right) - bevel, canvasTop),
                Gdiplus::PointF(float(rect.right), canvasTop),
                th::gdip(th::kShadowDeep, 0), th::gdip(th::kShadowDeep, 88));
            g.FillRectangle(&rightSh, float(rect.right) - bevel, canvasTop, bevel, canvasH);
        }

        // Compact floating signal-color legend pill (top-right inside canvas when room permits)
        if ((rect.right - rect.left) >= upx(440)) {
            const float legH = float(upx(24));
            const float legW = float(upx(204));
            const float legX = float(rect.right - upx(12)) - legW;
            const float legY = canvasTop + float(upx(8));
            Gdiplus::SolidBrush legBg(th::gdip(th::kBgTransportWell, 195));
            th::fillRoundedRect(g, legX, legY, legW, legH, float(upx(7)), legBg);
            Gdiplus::Pen legBd(th::gdip(th::kBorderMuted, 130), 1.0f);
            th::strokeRoundedRect(g, legX + 0.5f, legY + 0.5f, legW - 1.0f, legH - 1.0f, float(upx(7)), legBd);

            Gdiplus::Font legFont(&fam, float(upx(10)), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            const std::array<std::pair<const wchar_t*, th::Rgb>, 4> items = {{
                {L"音符", th::kAccentBright},
                {L"音频", th::kSignalOk},
                {L"触发", th::kSignalDanger},
                {L"时钟", th::kSignalClock}
            }};
            const float cellW = (legW - float(upx(12))) / 4.0f;
            const float dr = float(upx(3));
            for (size_t i = 0; i < items.size(); ++i) {
                const float cx = legX + float(upx(8)) + cellW * float(i);
                Gdiplus::SolidBrush dotB(th::gdip(items[i].second));
                g.FillEllipse(&dotB, cx, legY + legH * 0.5f - dr, dr * 2.0f, dr * 2.0f);
                Gdiplus::SolidBrush txtB(th::gdip(th::kTextMuted));
                g.DrawString(items[i].first, -1, &legFont,
                             Gdiplus::RectF(cx + dr * 2.5f + 1.0f, legY, cellW - dr * 2.5f, legH),
                             &sfLeft, &txtB);
            }
        }

        // Floating Canvas Zoom HUD pill (bottom-left)
        const int hudH = upx(30);
        const int hudPad = upx(12);
        const int btnW = upx(26);
        const int pctW = upx(46);
        const int fitW = upx(44);
        const int hudW = btnW * 2 + pctW + fitW + upx(14);
        hudBarRect_ = {rect.left + hudPad, rect.bottom - hudH - hudPad,
                       rect.left + hudPad + hudW, rect.bottom - hudPad};
        hudZoomOutRect_ = {hudBarRect_.left + upx(3), hudBarRect_.top + upx(3),
                           hudBarRect_.left + upx(3) + btnW, hudBarRect_.bottom - upx(3)};
        hudZoomInRect_ = {hudZoomOutRect_.right + pctW, hudBarRect_.top + upx(3),
                          hudZoomOutRect_.right + pctW + btnW, hudBarRect_.bottom - upx(3)};
        hudFitRect_ = {hudZoomInRect_.right + upx(5), hudBarRect_.top + upx(3),
                       hudBarRect_.right - upx(3), hudBarRect_.bottom - upx(3)};

        Gdiplus::SolidBrush hudBg(th::gdip(th::kBgTransportWell, 228));
        th::fillRoundedRect(g, float(hudBarRect_.left), float(hudBarRect_.top),
                            float(hudBarRect_.right - hudBarRect_.left), float(hudH), float(upx(8)), hudBg);
        Gdiplus::Pen hudBorder(th::gdip(th::kBorderMuted, 170), 1.0f);
        th::strokeRoundedRect(g, float(hudBarRect_.left) + 0.5f, float(hudBarRect_.top) + 0.5f,
                              float(hudBarRect_.right - hudBarRect_.left) - 1.0f, float(hudH) - 1.0f,
                              float(upx(8)), hudBorder);

        Gdiplus::Font hudFont(&fam, float(upx(11)), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::StringFormat sfCenter;
        sfCenter.SetAlignment(Gdiplus::StringAlignmentCenter);
        sfCenter.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        auto drawHudBtn = [&](const RECT& r, const wchar_t* label, CanvasHudHit hit) {
            const bool hot = hoverHud_ == hit;
            if (hot) {
                Gdiplus::SolidBrush hb(th::gdip(th::kBgSurface, 220));
                th::fillRoundedRect(g, float(r.left), float(r.top),
                                    float(r.right - r.left), float(r.bottom - r.top), float(upx(5)), hb);
            }
            Gdiplus::SolidBrush tb(th::gdip(hot ? th::kAccentBright : th::kTextPrimary));
            g.DrawString(label, -1, &hudFont,
                         Gdiplus::RectF(float(r.left), float(r.top), float(r.right - r.left), float(r.bottom - r.top)),
                         &sfCenter, &tb);
        };
        drawHudBtn(hudZoomOutRect_, L"−", CanvasHudHit::ZoomOut);
        drawHudBtn(hudZoomInRect_, L"+", CanvasHudHit::ZoomIn);
        drawHudBtn(hudFitRect_, L"适配", CanvasHudHit::Fit);

        const std::wstring zoomStr = std::to_wstring(int(std::round(zoom_ * 100.0))) + L"%";
        Gdiplus::SolidBrush pctBrush(th::gdip(th::kTextMuted));
        g.DrawString(zoomStr.c_str(), -1, &hudFont,
                     Gdiplus::RectF(float(hudZoomOutRect_.right), float(hudBarRect_.top),
                                    float(pctW), float(hudH)),
                     &sfCenter, &pctBrush);

        // Separator inside HUD pill
        Gdiplus::Pen hudSep(th::gdip(th::kBorderMuted, 110), 1.0f);
        g.DrawLine(&hudSep, float(hudZoomInRect_.right + upx(2)), float(hudBarRect_.top + upx(6)),
                   float(hudZoomInRect_.right + upx(2)), float(hudBarRect_.bottom - upx(6)));

        // Bottom-right non-clipping hint pill (auto-hides if canvas too narrow)
        const int availHintW = int(rect.right - hudPad) - int(hudBarRect_.right + upx(12));
        if (availHintW >= upx(240)) {
            const wchar_t* hint = availHintW >= upx(380)
                ? L"拖空白平移 · 滚轮缩放 · 拖端口连线 · 右键输入端断线 · Del 删除"
                : L"拖空白平移 · 滚轮缩放 · 拖端口连线";
            Gdiplus::Font hintFont(&fam, float(upx(11)), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            Gdiplus::RectF measured;
            g.MeasureString(hint, -1, &hintFont, Gdiplus::PointF(0, 0), &measured);
            const float hw = std::min(float(availHintW), measured.Width + float(upx(18)));
            const float hx = float(rect.right - hudPad) - hw;
            const float hy = float(hudBarRect_.top);
            Gdiplus::SolidBrush hbg(th::gdip(th::kBgTransportWell, 195));
            th::fillRoundedRect(g, hx, hy, hw, float(hudH), float(upx(8)), hbg);
            Gdiplus::Pen hbd(th::gdip(th::kBorderSubtle, 140), 1.0f);
            th::strokeRoundedRect(g, hx + 0.5f, hy + 0.5f, hw - 1.0f, float(hudH) - 1.0f, float(upx(8)), hbd);
            Gdiplus::SolidBrush htb(th::gdip(th::kTextMuted, 220));
            g.DrawString(hint, -1, &hintFont, Gdiplus::RectF(hx + float(upx(8)), hy, hw - float(upx(16)), float(hudH)),
                         &sfCenter, &htb);
        }

        g.Restore(saved);
    }

    // -----------------------------------------------------------------------
    // GDI+ Painting: Studio Chrome (Toolbar, Sidebar, Inspector, Status Bar)
    // -----------------------------------------------------------------------
    void drawToolbarChrome(Gdiplus::Graphics& g, int clientW) {
        const float thH = float(toolbarHeight());
        Gdiplus::LinearGradientBrush barBg(
            Gdiplus::PointF(0.0f, 0.0f), Gdiplus::PointF(0.0f, thH),
            th::gdip(th::kBgToolbarTop), th::gdip(th::kBgToolbarBottom));
        g.FillRectangle(&barBg, 0.0f, 0.0f, float(clientW), thH);

        // Top subtle sheen & bottom structural border
        Gdiplus::Pen topSheen(th::gdip(th::kHighlightSheen, 24), 1.0f);
        g.DrawLine(&topSheen, 0.0f, 0.5f, float(clientW), 0.5f);
        Gdiplus::Pen botBorder(th::gdip(th::kBorderMuted, 130), 1.0f);
        g.DrawLine(&botBorder, 0.0f, thH - 0.5f, float(clientW), thH - 0.5f);

        // Brand emblem on far left
        const float padX = float(upx(12));
        const float iconS = float(upx(26));
        const float iconY = (thH - iconS) * 0.5f;
        Gdiplus::LinearGradientBrush badgeBg(
            Gdiplus::PointF(padX, iconY), Gdiplus::PointF(padX, iconY + iconS),
            th::gdip(th::kBgSurface), th::gdip(th::kBgCanvas));
        th::fillRoundedRect(g, padX, iconY, iconS, iconS, float(upx(6)), badgeBg);
        Gdiplus::Pen badgeRim(th::gdip(th::kAccentPrimary, 210), 1.1f);
        th::strokeRoundedRect(g, padX + 0.5f, iconY + 0.5f, iconS - 1.0f, iconS - 1.0f, float(upx(6)), badgeRim);

        // Mini patch curve inside emblem
        const float ex1 = padX + iconS * 0.24f, ey1 = iconY + iconS * 0.64f;
        const float ex2 = padX + iconS * 0.50f, ey2 = iconY + iconS * 0.36f;
        const float ex3 = padX + iconS * 0.76f, ey3 = iconY + iconS * 0.56f;
        Gdiplus::Pen ew1(th::gdip(th::kAccentBright), 1.5f);
        g.DrawBezier(&ew1, ex1, ey1, ex1 + iconS * 0.14f, ey1, ex2 - iconS * 0.14f, ey2, ex2, ey2);
        Gdiplus::Pen ew2(th::gdip(th::kSignalOk), 1.5f);
        g.DrawBezier(&ew2, ex2, ey2, ex2 + iconS * 0.14f, ey2, ex3 - iconS * 0.14f, ey3, ex3, ey3);
        auto edot = [&](float cx, float cy, th::Rgb c) {
            Gdiplus::SolidBrush b(th::gdip(c));
            g.FillEllipse(&b, cx - 2.2f, cy - 2.2f, 4.4f, 4.4f);
        };
        edot(ex1, ey1, th::kAccentBright);
        edot(ex2, ey2, th::kAccentSecondary);
        edot(ex3, ey3, th::kSignalOk);

        // Brand title & version pill
        Gdiplus::FontFamily fam(L"Microsoft YaHei UI");
        Gdiplus::Font brandFont(&fam, float(upx(14)), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font verFont(&fam, float(upx(10)), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::StringFormat sfL, sfC;
        sfL.SetAlignment(Gdiplus::StringAlignmentNear);
        sfL.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sfC.SetAlignment(Gdiplus::StringAlignmentCenter);
        sfC.SetLineAlignment(Gdiplus::StringAlignmentCenter);

        Gdiplus::SolidBrush brandBrush(th::gdip(th::kTextBright));
        g.DrawString(L"Soundnet", -1, &brandFont,
                     Gdiplus::RectF(padX + iconS + float(upx(8)), 0.0f, float(upx(76)), thH), &sfL, &brandBrush);

        const float vx = padX + iconS + float(upx(80));
        const float vw = float(upx(32)), vh = float(upx(18));
        const float vy = (thH - vh) * 0.5f;
        Gdiplus::SolidBrush verBg(th::gdip(th::kBgSurface));
        th::fillRoundedRect(g, vx, vy, vw, vh, float(upx(5)), verBg);
        Gdiplus::Pen verBorder(th::gdip(th::kAccentPrimary, 150), 1.0f);
        th::strokeRoundedRect(g, vx + 0.5f, vy + 0.5f, vw - 1.0f, vh - 1.0f, float(upx(5)), verBorder);
        Gdiplus::SolidBrush verTxt(th::gdip(th::kAccentBright));
        g.DrawString(L"3.0", -1, &verFont, Gdiplus::RectF(vx, vy, vw, vh), &sfC, &verTxt);

        // Recessed Metallic Transport Capsule around Play/Stop/Panic + Status LED
        if (transportWellRect_.right > transportWellRect_.left) {
            const float tx = float(transportWellRect_.left), ty = float(transportWellRect_.top);
            const float tw = float(transportWellRect_.right - transportWellRect_.left);
            const float thh = float(transportWellRect_.bottom - transportWellRect_.top);
            Gdiplus::SolidBrush wellBg(th::gdip(th::kBgTransportWell));
            th::fillRoundedRect(g, tx, ty, tw, thh, float(upx(9)), wellBg);
            Gdiplus::Pen wellBorder(th::gdip(studio_.playing() ? th::kSignalOk : th::kBorderMuted,
                                             studio_.playing() ? 160 : 120), 1.0f);
            th::strokeRoundedRect(g, tx + 0.5f, ty + 0.5f, tw - 1.0f, thh - 1.0f, float(upx(9)), wellBorder);
        }

        if (transportBadgeRect_.right > transportBadgeRect_.left) {
            const float bx = float(transportBadgeRect_.left), by = float(transportBadgeRect_.top);
            const float bw = float(transportBadgeRect_.right - transportBadgeRect_.left);
            const float bh = float(transportBadgeRect_.bottom - transportBadgeRect_.top);
            const bool active = studio_.playing();
            const th::Rgb dotCol = active ? th::kSignalOk : th::kTextSubtle;
            const float dr = float(upx(4));
            if (active) {
                Gdiplus::SolidBrush glow(th::gdip(th::kSignalOk, 75));
                g.FillEllipse(&glow, bx + float(upx(6)) - dr * 1.7f, by + bh * 0.5f - dr * 1.7f,
                              dr * 3.4f, dr * 3.4f);
            }
            Gdiplus::SolidBrush dot(th::gdip(dotCol));
            g.FillEllipse(&dot, bx + float(upx(6)) - dr, by + bh * 0.5f - dr, dr * 2.0f, dr * 2.0f);

            const std::wstring readout = active
                ? (L"运行中 · " + std::to_wstring(int(studio_.sampleRate() / 1000.0)) + L"kHz")
                : (L"待机 · " + std::to_wstring(int(studio_.sampleRate() / 1000.0)) + L"kHz");
            Gdiplus::Font stFont(&fam, float(upx(11)), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
            Gdiplus::SolidBrush stBrush(th::gdip(active ? th::kSignalOk : th::kTextMuted));
            g.DrawString(readout.c_str(), -1, &stFont,
                         Gdiplus::RectF(bx + float(upx(16)), by, bw - float(upx(18)), bh), &sfL, &stBrush);
        }
    }

    void drawSidebarChrome(Gdiplus::Graphics& g, const RECT& client, const RECT& canvas) {
        const float left = 0.0f;
        const float top = float(toolbarHeight());
        const float w = float(canvas.left);
        const float h = float(client.bottom - statusHeight() - toolbarHeight());

        Gdiplus::SolidBrush bg(th::gdip(th::kBgSidebar));
        g.FillRectangle(&bg, left, top, w, h);
        Gdiplus::Pen divider(th::gdip(th::kBorderMuted, 130), 1.0f);
        g.DrawLine(&divider, w - 0.5f, top, w - 0.5f, top + h);

        Gdiplus::FontFamily fam(L"Microsoft YaHei UI");
        Gdiplus::Font headFont(&fam, float(upx(13)), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font chipFont(&fam, float(upx(11)), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font smallFont(&fam, float(upx(10)), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::StringFormat sfL, sfC;
        sfL.SetAlignment(Gdiplus::StringAlignmentNear);
        sfL.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sfC.SetAlignment(Gdiplus::StringAlignmentCenter);
        sfC.SetLineAlignment(Gdiplus::StringAlignmentCenter);

        // Header title & count badge
        const float pad = float(upx(12));
        Gdiplus::SolidBrush titleBrush(th::gdip(th::kTextBright));
        g.DrawString(L"节点库", -1, &headFont,
                     Gdiplus::RectF(pad, top + float(upx(8)), w - pad * 2.0f - float(upx(44)), float(upx(24))),
                     &sfL, &titleBrush);

        const std::wstring countStr = std::to_wstring(visiblePaletteCount_);
        const float cw = float(upx(34)), ch = float(upx(20));
        const float cx = w - pad - cw, cy = top + float(upx(10));
        Gdiplus::SolidBrush countBg(th::gdip(th::kBgPanelCard));
        th::fillRoundedRect(g, cx, cy, cw, ch, float(upx(10)), countBg);
        Gdiplus::SolidBrush countTxt(th::gdip(th::kTextMuted));
        g.DrawString(countStr.c_str(), -1, &chipFont, Gdiplus::RectF(cx, cy, cw, ch), &sfC, &countTxt);

        // Search box recessed frame + magnifying glass icon
        const bool searchFocused = GetFocus() == search_;
        const float sx = float(searchBoxRect_.left), sy = float(searchBoxRect_.top);
        const float sw = float(searchBoxRect_.right - searchBoxRect_.left);
        const float sh = float(searchBoxRect_.bottom - searchBoxRect_.top);
        Gdiplus::SolidBrush sbg(th::gdip(th::kBgInput));
        th::fillRoundedRect(g, sx, sy, sw, sh, float(upx(7)), sbg);
        Gdiplus::Pen sbd(th::gdip(searchFocused ? th::kAccentPrimary : th::kBorderMuted,
                                  searchFocused ? 235 : 140), 1.0f);
        th::strokeRoundedRect(g, sx + 0.5f, sy + 0.5f, sw - 1.0f, sh - 1.0f, float(upx(7)), sbd);

        // Magnifier glyph
        const float mx = sx + float(upx(10)), my = sy + sh * 0.5f - float(upx(1));
        const float mr = float(upx(4));
        Gdiplus::Pen mpen(th::gdip(searchFocused ? th::kAccentPrimary : th::kTextSubtle), 1.3f);
        g.DrawEllipse(&mpen, mx - mr, my - mr, mr * 2.0f, mr * 2.0f);
        g.DrawLine(&mpen, mx + mr * 0.72f, my + mr * 0.72f, mx + mr * 1.55f, my + mr * 1.55f);

        // Category filter pills
        for (size_t i = 0; i < kCategoryTabs.size(); ++i) {
            const RECT& r = categoryRects_[i];
            const bool active = int(i) == categoryFilter_;
            const bool hot = int(i) == hoverCategory_;
            const float rx = float(r.left), ry = float(r.top);
            const float rw = float(r.right - r.left), rh = float(r.bottom - r.top);
            const th::Rgb fill = active ? th::kBgSurface : (hot ? th::kButtonHoverBottom : th::kBgPanelCard);
            Gdiplus::SolidBrush pb(th::gdip(fill));
            th::fillRoundedRect(g, rx, ry, rw, rh, float(upx(6)), pb);
            if (active || hot) {
                Gdiplus::Pen pbd(th::gdip(active ? th::kAccentPrimary : th::kBorderMuted, active ? 210 : 140), 1.0f);
                th::strokeRoundedRect(g, rx + 0.5f, ry + 0.5f, rw - 1.0f, rh - 1.0f, float(upx(6)), pbd);
            }
            Gdiplus::SolidBrush ptb(th::gdip(active ? th::kAccentBright : th::kTextMuted));
            g.DrawString(kCategoryTabs[i].label, -1, &chipFont,
                         Gdiplus::RectF(rx, ry, rw, rh), &sfC, &ptb);
        }

        // Palette container outer subtle frame
        const float px0 = float(paletteFrameRect_.left), py0 = float(paletteFrameRect_.top);
        const float pw = float(paletteFrameRect_.right - paletteFrameRect_.left);
        const float ph = float(paletteFrameRect_.bottom - paletteFrameRect_.top);
        Gdiplus::Pen pframe(th::gdip(th::kBorderSubtle, 160), 1.0f);
        th::strokeRoundedRect(g, px0 + 0.5f, py0 + 0.5f, pw - 1.0f, ph - 1.0f, float(upx(7)), pframe);

        // Sidebar footer hint
        Gdiplus::SolidBrush footBrush(th::gdip(th::kTextSubtle));
        g.DrawString(L"双击或按 Enter 插入节点", -1, &smallFont,
                     Gdiplus::RectF(pad, float(paletteFrameRect_.bottom) + float(upx(4)),
                                    w - pad * 2.0f, float(upx(18))),
                     &sfC, &footBrush);
    }

    void drawInspectorChrome(Gdiplus::Graphics& g, const RECT& client, const RECT& canvas) {
        const float left = float(canvas.right);
        const float top = float(toolbarHeight());
        const float w = float(client.right - canvas.right);
        const float h = float(client.bottom - statusHeight() - toolbarHeight());

        Gdiplus::SolidBrush bg(th::gdip(th::kBgSidebar));
        g.FillRectangle(&bg, left, top, w, h);
        Gdiplus::Pen divider(th::gdip(th::kBorderMuted, 130), 1.0f);
        g.DrawLine(&divider, left + 0.5f, top, left + 0.5f, top + h);

        Gdiplus::FontFamily fam(L"Microsoft YaHei UI");
        Gdiplus::Font titleFont(&fam, float(upx(15)), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font subFont(&fam, float(upx(11)), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font labelFont(&fam, float(upx(12)), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font chipFont(&fam, float(upx(10)), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::StringFormat sfL, sfR, sfC;
        sfL.SetAlignment(Gdiplus::StringAlignmentNear);
        sfL.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sfL.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
        sfL.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
        sfR.SetAlignment(Gdiplus::StringAlignmentFar);
        sfR.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sfR.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
        sfR.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
        sfC.SetAlignment(Gdiplus::StringAlignmentCenter);
        sfC.SetLineAlignment(Gdiplus::StringAlignmentCenter);

        const auto* item = node(studio_.selected());
        const auto* spec = item && !item->unavailable ? tri::nodeSpec(item->type) : nullptr;
        const float hx = float(inspectorHeaderRect_.left), hy = float(inspectorHeaderRect_.top);
        const float hw = float(inspectorHeaderRect_.right - inspectorHeaderRect_.left);
        const float hh = float(inspectorHeaderRect_.bottom - inspectorHeaderRect_.top);

        // Inspector header card
        Gdiplus::LinearGradientBrush hbg(
            Gdiplus::PointF(hx, hy), Gdiplus::PointF(hx, hy + hh),
            th::gdip(th::kCardTop), th::gdip(th::kBgPanelCard));
        th::fillRoundedRect(g, hx, hy, hw, hh, float(upx(8)), hbg);
        Gdiplus::Pen hbd(th::gdip(th::kBorderMuted, 150), 1.0f);
        th::strokeRoundedRect(g, hx + 0.5f, hy + 0.5f, hw - 1.0f, hh - 1.0f, float(upx(8)), hbd);

        if (!item) {
            // Empty state: Inspector header + Project Overview card + Shortcuts card
            Gdiplus::SolidBrush accentBar(th::gdip(th::kAccentPrimary));
            th::fillRoundedRect(g, hx + float(upx(10)), hy + float(upx(12)),
                                float(upx(3)), hh - float(upx(24)), 1.5f, accentBar);
            Gdiplus::SolidBrush tb(th::gdip(th::kTextBright));
            g.DrawString(L"参数检查器", -1, &titleFont,
                         Gdiplus::RectF(hx + float(upx(20)), hy + float(upx(8)), hw - float(upx(28)), float(upx(22))),
                         &sfL, &tb);
            Gdiplus::SolidBrush sb(th::gdip(th::kTextMuted));
            g.DrawString(L"点击画布中的节点以编辑参数", -1, &subFont,
                         Gdiplus::RectF(hx + float(upx(20)), hy + float(upx(30)), hw - float(upx(28)), float(upx(16))),
                         &sfL, &sb);

            // Project summary card
            const float cy = hy + hh + float(upx(12));
            const float ch = float(upx(146));
            Gdiplus::SolidBrush cbg(th::gdip(th::kBgPanelCard));
            th::fillRoundedRect(g, hx, cy, hw, ch, float(upx(8)), cbg);
            Gdiplus::Pen cbd(th::gdip(th::kBorderSubtle), 1.0f);
            th::strokeRoundedRect(g, hx + 0.5f, cy + 0.5f, hw - 1.0f, ch - 1.0f, float(upx(8)), cbd);

            Gdiplus::SolidBrush secBrush(th::gdip(th::kAccentPrimary));
            g.DrawString(L"工程概览", -1, &chipFont,
                         Gdiplus::RectF(hx + float(upx(12)), cy + float(upx(10)), hw - float(upx(24)), float(upx(16))),
                         &sfL, &secBrush);

            const std::wstring projName = studio_.path().empty() ? L"未命名工程" : studio_.path().filename().wstring();
            const std::wstring graphInfo = std::to_wstring(studio_.graph().nodes.size()) + L" 个节点 · " +
                                           std::to_wstring(studio_.graph().edges.size()) + L" 条连接";
            const std::wstring rateInfo = std::to_wstring(int(studio_.sampleRate())) + L" Hz · Float32";
            const std::wstring dirtyInfo = studio_.dirty() ? L"有未保存更改" : L"已同步";

            const std::array<std::pair<const wchar_t*, std::wstring>, 4> stats = {{
                {L"工程文件", projName},
                {L"图规模", graphInfo},
                {L"音频输出", rateInfo},
                {L"保存状态", dirtyInfo}
            }};
            float ry = cy + float(upx(34));
            for (const auto& kv : stats) {
                Gdiplus::SolidBrush kb(th::gdip(th::kTextMuted));
                Gdiplus::SolidBrush vb(th::gdip(th::kTextPrimary));
                g.DrawString(kv.first, -1, &subFont,
                             Gdiplus::RectF(hx + float(upx(12)), ry, float(upx(64)), float(upx(22))), &sfL, &kb);
                g.DrawString(kv.second.c_str(), -1, &labelFont,
                             Gdiplus::RectF(hx + float(upx(76)), ry, hw - float(upx(88)), float(upx(22))), &sfR, &vb);
                ry += float(upx(26));
            }

            // Shortcut reference card
            const float ky = cy + ch + float(upx(12));
            const float kh = float(upx(166));
            if (ky + kh < float(client.bottom - statusHeight() - upx(8))) {
                th::fillRoundedRect(g, hx, ky, hw, kh, float(upx(8)), cbg);
                th::strokeRoundedRect(g, hx + 0.5f, ky + 0.5f, hw - 1.0f, kh - 1.0f, float(upx(8)), cbd);
                g.DrawString(L"快捷操作", -1, &chipFont,
                             Gdiplus::RectF(hx + float(upx(12)), ky + float(upx(10)), hw - float(upx(24)), float(upx(16))),
                             &sfL, &secBrush);
                const std::array<std::pair<const wchar_t*, const wchar_t*>, 5> keys = {{
                    {L"Space", L"播放 / 停止"},
                    {L"Home", L"适配全部节点"},
                    {L"Delete", L"删除选中节点"},
                    {L"Ctrl+Z/Y", L"撤销 / 重做"},
                    {L"Ctrl+S", L"保存工程"}
                }};
                float sy = ky + float(upx(34));
                for (const auto& pair : keys) {
                    const float kw = float(upx(62)), kbh = float(upx(19));
                    Gdiplus::SolidBrush capBg(th::gdip(th::kBgInput));
                    th::fillRoundedRect(g, hx + float(upx(12)), sy + 1.0f, kw, kbh, float(upx(4)), capBg);
                    Gdiplus::Pen capBd(th::gdip(th::kBorderMuted, 130), 1.0f);
                    th::strokeRoundedRect(g, hx + float(upx(12)) + 0.5f, sy + 1.5f, kw - 1.0f, kbh - 1.0f, float(upx(4)), capBd);
                    Gdiplus::SolidBrush capTxt(th::gdip(th::kAccentBright));
                    g.DrawString(pair.first, -1, &chipFont,
                                 Gdiplus::RectF(hx + float(upx(12)), sy + 1.0f, kw, kbh), &sfC, &capTxt);
                    Gdiplus::SolidBrush descTxt(th::gdip(th::kTextMuted));
                    g.DrawString(pair.second, -1, &subFont,
                                 Gdiplus::RectF(hx + float(upx(82)), sy, hw - float(upx(94)), float(upx(21))), &sfL, &descTxt);
                    sy += float(upx(25));
                }
            }
            return;
        }

        // Populated Inspector Header
        const th::Rgb accent = th::nodeAccent(spec);
        Gdiplus::SolidBrush accentBar(th::gdip(accent));
        th::fillRoundedRect(g, hx + float(upx(10)), hy + float(upx(11)),
                            float(upx(4)), hh - float(upx(22)), 2.0f, accentBar);

        const std::wstring nodeName = (spec ? wide(spec->title ? spec->title : spec->key)
                                            : (L"不可用 · " + wide(item->key))) +
                                      L"  #" + std::to_wstring(item->id);
        const float delReserve = (deleteButton_ && IsWindowVisible(deleteButton_)) ? float(upx(78)) : float(upx(12));
        Gdiplus::SolidBrush tb(th::gdip(th::kTextBright));
        g.DrawString(nodeName.c_str(), -1, &titleFont,
                     Gdiplus::RectF(hx + float(upx(20)), hy + float(upx(9)),
                                    std::max(40.0f, hw - float(upx(24)) - delReserve), float(upx(24))),
                     &sfL, &tb);

        const std::wstring subText = (spec && spec->category ? wide(spec->category) + L" · " : L"") + wide(item->key);
        Gdiplus::SolidBrush sb(th::gdip(th::kTextMuted));
        g.DrawString(subText.c_str(), -1, &subFont,
                     Gdiplus::RectF(hx + float(upx(20)), hy + float(upx(34)), hw - float(upx(28)), float(upx(18))),
                     &sfL, &sb);

        if (spec && spec->help && *spec->help) {
            const std::wstring helpText = localizedText(item->type, spec->help);
            Gdiplus::SolidBrush hb(th::gdip(th::kTextSubtle));
            g.DrawString(helpText.c_str(), -1, &subFont,
                         Gdiplus::RectF(hx + float(upx(20)), hy + float(upx(56)), hw - float(upx(28)), float(upx(20))),
                         &sfL, &hb);
        }

        // Draw visible parameter cards, labels, input frames, and tactile sliders
        const HWND focused = GetFocus();
        for (size_t i = 0; i < fields_.size(); ++i) {
            const auto& f = fields_[i];
            if (!f.visible) continue;
            const float cx = float(f.cardRect.left), cy = float(f.cardRect.top);
            const float cw = float(f.cardRect.right - f.cardRect.left);
            const float ch = float(f.cardRect.bottom - f.cardRect.top);
            const bool isFocused = (focused == f.edit) || (int(i) == draggingSlider_);

            Gdiplus::SolidBrush cardBg(th::gdip(th::kBgPanelCard));
            th::fillRoundedRect(g, cx, cy, cw, ch, float(upx(7)), cardBg);
            Gdiplus::Pen cardBd(th::gdip(isFocused ? th::kAccentPrimary : th::kBorderSubtle,
                                         isFocused ? 185 : 170), 1.0f);
            th::strokeRoundedRect(g, cx + 0.5f, cy + 0.5f, cw - 1.0f, ch - 1.0f, float(upx(7)), cardBd);

            // Parameter title & optional unit pill
            const float lx = cx + float(upx(10));
            const float ly = !f.textID.empty() ? (cy + float(upx(5))) : (cy + float(upx(7)));
            const float lw = !f.textID.empty()
                ? (cw - float(upx(20)))
                : std::max(40.0f, float(f.editFrame.left) - lx - float(upx(8)));

            std::wstring displayLabel = f.title;
            if (!f.unit.empty()) displayLabel += L"  (" + f.unit + L")";
            Gdiplus::SolidBrush lb(th::gdip(th::kTextPrimary));
            g.DrawString(displayLabel.c_str(), -1, &labelFont,
                         Gdiplus::RectF(lx, ly, lw, float(upx(22))), &sfL, &lb);

            // Custom recessed frame around non-combobox EDIT controls
            if (!f.choices && f.editFrame.right > f.editFrame.left) {
                const float ex = float(f.editFrame.left), ey = float(f.editFrame.top);
                const float ew = float(f.editFrame.right - f.editFrame.left);
                const float eh = float(f.editFrame.bottom - f.editFrame.top);
                Gdiplus::SolidBrush ebg(th::gdip(f.readOnly ? th::kBgInputReadOnly : th::kBgInput));
                th::fillRoundedRect(g, ex, ey, ew, eh, float(upx(5)), ebg);
                Gdiplus::Pen ebd(th::gdip(isFocused ? th::kAccentPrimary : th::kBorderMuted,
                                          isFocused ? 235 : 150), 1.0f);
                th::strokeRoundedRect(g, ex + 0.5f, ey + 0.5f, ew - 1.0f, eh - 1.0f, float(upx(5)), ebd);
            }

            // Interactive tactile slider track for bounded numeric parameters
            if (f.hasSlider && f.sliderRect.right > f.sliderRect.left) {
                const float sx = float(f.sliderRect.left);
                const float sw = float(f.sliderRect.right - f.sliderRect.left);
                const float smid = float(f.sliderRect.top + f.sliderRect.bottom) * 0.5f;
                const float railH = float(upx(5));
                const double t = std::clamp((f.currentVal - f.minVal) / std::max(1e-9, f.maxVal - f.minVal), 0.0, 1.0);
                const float fillW = float(sw * t);

                Gdiplus::SolidBrush groove(th::gdip(th::kBgInput));
                th::fillRoundedRect(g, sx, smid - railH * 0.5f, sw, railH, railH * 0.5f, groove);

                if (fillW > 1.0f) {
                    Gdiplus::LinearGradientBrush fill(
                        Gdiplus::PointF(sx, smid), Gdiplus::PointF(sx + std::max(fillW, 4.0f), smid),
                        th::gdip(th::kBgSurface), th::gdip(th::kAccentPrimary));
                    th::fillRoundedRect(g, sx, smid - railH * 0.5f, fillW, railH, railH * 0.5f, fill);
                }

                const float thumbR = float(upx(5));
                const float thumbX = std::clamp(sx + fillW, sx + thumbR, sx + sw - thumbR);
                Gdiplus::SolidBrush thumbRing(th::gdip(th::kBgSurface));
                g.FillEllipse(&thumbRing, thumbX - thumbR - 1.2f, smid - thumbR - 1.2f,
                              (thumbR + 1.2f) * 2.0f, (thumbR + 1.2f) * 2.0f);
                Gdiplus::SolidBrush thumb(th::gdip(isFocused ? th::kAccentBright : th::kTextBright));
                g.FillEllipse(&thumb, thumbX - thumbR, smid - thumbR, thumbR * 2.0f, thumbR * 2.0f);
            }
        }
    }

    void drawStatusBarChrome(Gdiplus::Graphics& g, const RECT& client) {
        const float sh = float(statusHeight());
        const float top = float(client.bottom) - sh;
        const float w = float(client.right);

        Gdiplus::SolidBrush bg(th::gdip(th::kBgStatusBar));
        g.FillRectangle(&bg, 0.0f, top, w, sh);
        Gdiplus::Pen rule(th::gdip(th::kBorderMuted, 120), 1.0f);
        g.DrawLine(&rule, 0.0f, top + 0.5f, w, top + 0.5f);

        Gdiplus::FontFamily fam(L"Microsoft YaHei UI");
        Gdiplus::Font f(&fam, float(upx(11)), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::StringFormat sfL, sfR;
        sfL.SetAlignment(Gdiplus::StringAlignmentNear);
        sfL.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sfL.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
        sfL.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
        sfR.SetAlignment(Gdiplus::StringAlignmentFar);
        sfR.SetLineAlignment(Gdiplus::StringAlignmentCenter);

        const th::Rgb dotCol = statusIsError_ ? th::kSignalDanger
                                              : (studio_.playing() ? th::kSignalOk
                                                                   : (studio_.dirty() ? th::kSignalWarn : th::kTextSubtle));
        const float dr = float(upx(4));
        Gdiplus::SolidBrush dot(th::gdip(dotCol));
        g.FillEllipse(&dot, float(upx(12)), top + sh * 0.5f - dr, dr * 2.0f, dr * 2.0f);

        const std::wstring rightSummary =
            std::to_wstring(studio_.graph().nodes.size()) + L" 个节点 · " +
            std::to_wstring(studio_.graph().edges.size()) + L" 条连接  |  " +
            std::to_wstring(int(std::round(zoom_ * 100.0))) + L"%  |  " +
            std::to_wstring(int(studio_.sampleRate())) + L" Hz";

        const float rightW = float(upx(260));
        Gdiplus::SolidBrush leftTxt(th::gdip(statusIsError_ ? th::kSignalDanger : th::kTextPrimary));
        g.DrawString(statusText_.c_str(), -1, &f,
                     Gdiplus::RectF(float(upx(24)), top, std::max(80.0f, w - rightW - float(upx(36))), sh),
                     &sfL, &leftTxt);
        Gdiplus::SolidBrush rightTxt(th::gdip(th::kTextMuted));
        g.DrawString(rightSummary.c_str(), -1, &f,
                     Gdiplus::RectF(w - rightW - float(upx(12)), top, rightW, sh), &sfR, &rightTxt);
    }

    void paint() {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(window_, &ps);
        RECT client{};
        GetClientRect(window_, &client);
        const int cw = client.right - client.left;
        const int ch = client.bottom - client.top;
        if (cw <= 0 || ch <= 0) {
            EndPaint(window_, &ps);
            return;
        }

        HDC memDC = CreateCompatibleDC(dc);
        HBITMAP bmp = CreateCompatibleBitmap(dc, cw, ch);
        if (memDC && bmp) {
            HGDIOBJ oldBmp = SelectObject(memDC, bmp);
            {
                Gdiplus::Graphics g(memDC);
                g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
                g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

                const RECT canvas = canvasRect();
                drawToolbarChrome(g, cw);
                drawSidebarChrome(g, client, canvas);
                drawCanvas(g, canvas);
                drawInspectorChrome(g, client, canvas);
                drawStatusBarChrome(g, client);
            }
            BitBlt(dc, 0, 0, cw, ch, memDC, 0, 0, SRCCOPY);
            SelectObject(memDC, oldBmp);
        }
        if (bmp) DeleteObject(bmp);
        if (memDC) DeleteDC(memDC);
        EndPaint(window_, &ps);
    }

    // -----------------------------------------------------------------------
    // Owner-drawn modern buttons, palette rows, and dark combobox items
    // -----------------------------------------------------------------------
    void drawButtonGlyph(Gdiplus::Graphics& g, int id, float cx, float cy, float sz, th::Rgb ink) {
        Gdiplus::Pen p(th::gdip(ink), 1.4f);
        p.SetStartCap(Gdiplus::LineCapRound);
        p.SetEndCap(Gdiplus::LineCapRound);
        p.SetLineJoin(Gdiplus::LineJoinRound);
        Gdiplus::SolidBrush b(th::gdip(ink));
        const float r = sz * 0.5f;

        switch (id) {
            case kPlay: {
                Gdiplus::PointF tri[3] = {
                    {cx - r * 0.55f, cy - r * 0.85f},
                    {cx + r * 0.90f, cy},
                    {cx - r * 0.55f, cy + r * 0.85f}
                };
                g.FillPolygon(&b, tri, 3);
                break;
            }
            case kStop: {
                g.FillRectangle(&b, cx - r * 0.68f, cy - r * 0.68f, r * 1.36f, r * 1.36f);
                break;
            }
            case kPanic: {
                g.DrawEllipse(&p, cx - r * 0.78f, cy - r * 0.78f, r * 1.56f, r * 1.56f);
                g.DrawLine(&p, cx - r * 0.52f, cy + r * 0.52f, cx + r * 0.52f, cy - r * 0.52f);
                break;
            }
            case kUndo: {
                g.DrawArc(&p, cx - r * 0.6f, cy - r * 0.45f, r * 1.3f, r * 1.0f, 200.0f, 220.0f);
                g.DrawLine(&p, cx - r * 0.75f, cy - r * 0.15f, cx - r * 0.25f, cy - r * 0.65f);
                g.DrawLine(&p, cx - r * 0.75f, cy - r * 0.15f, cx - r * 0.18f, cy + r * 0.18f);
                break;
            }
            case kRedo: {
                g.DrawArc(&p, cx - r * 0.7f, cy - r * 0.45f, r * 1.3f, r * 1.0f, 120.0f, 220.0f);
                g.DrawLine(&p, cx + r * 0.75f, cy - r * 0.15f, cx + r * 0.25f, cy - r * 0.65f);
                g.DrawLine(&p, cx + r * 0.75f, cy - r * 0.15f, cx + r * 0.18f, cy + r * 0.18f);
                break;
            }
            case kFit: {
                const float k = r * 0.75f, c = r * 0.32f;
                g.DrawLine(&p, cx - k, cy - k, cx - k + c, cy - k);
                g.DrawLine(&p, cx - k, cy - k, cx - k, cy - k + c);
                g.DrawLine(&p, cx + k, cy - k, cx + k - c, cy - k);
                g.DrawLine(&p, cx + k, cy - k, cx + k, cy - k + c);
                g.DrawLine(&p, cx - k, cy + k, cx - k + c, cy + k);
                g.DrawLine(&p, cx - k, cy + k, cx - k, cy + k - c);
                g.DrawLine(&p, cx + k, cy + k, cx + k - c, cy + k);
                g.DrawLine(&p, cx + k, cy + k, cx + k, cy + k - c);
                break;
            }
            case kDeleteNode: {
                const float d = r * 0.58f;
                g.DrawLine(&p, cx - d, cy - d, cx + d, cy + d);
                g.DrawLine(&p, cx + d, cy - d, cx - d, cy + d);
                break;
            }
            default:
                break;
        }
    }

    void drawOwnerButton(const DRAWITEMSTRUCT* dis) {
        const RECT& r = dis->rcItem;
        const int w = r.right - r.left, h = r.bottom - r.top;
        if (w <= 0 || h <= 0) return;

        HDC memDC = CreateCompatibleDC(dis->hDC);
        HBITMAP bmp = CreateCompatibleBitmap(dis->hDC, w, h);
        HGDIOBJ oldBmp = SelectObject(memDC, bmp);
        {
            Gdiplus::Graphics g(memDC);
            g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

            const int id = int(dis->CtlID);
            const bool disabled = (dis->itemState & ODS_DISABLED) != 0;
            const bool pressed = (dis->itemState & ODS_SELECTED) != 0;
            const bool hovered = !disabled && (hoverControl_ == dis->hwndItem);
            const bool inTransport = (id == kPlay || id == kStop || id == kPanic);

            // Paint matching parent strip behind rounded button corners
            const th::Rgb parentBg = inTransport ? th::kBgTransportWell
                                                 : (id == kDeleteNode ? th::kCardTop : th::kBgToolbarTop);
            Gdiplus::SolidBrush clearB(th::gdip(parentBg));
            g.FillRectangle(&clearB, 0, 0, w, h);

            const float radius = float(upx(6));
            th::Rgb topCol = disabled ? th::kButtonDisabled
                                      : (pressed ? th::kButtonPress : (hovered ? th::kButtonHoverTop : th::kButtonTop));
            th::Rgb botCol = disabled ? th::kButtonDisabled
                                      : (pressed ? th::kButtonPress : (hovered ? th::kButtonHoverBottom : th::kButtonBottom));
            th::Rgb borderCol = disabled ? th::kBorderSubtle : (hovered ? th::kBorderMetal : th::kBorderMuted);
            th::Rgb textCol = disabled ? th::kTextDisabled : th::kTextPrimary;
            th::Rgb iconCol = textCol;

            if (id == kPlay) {
                if (!disabled) {
                    topCol = hovered ? th::blend(th::kSignalOk, th::kBgSurface, 0.58)
                                     : th::blend(th::kSignalOk, th::kButtonTop, 0.72);
                    botCol = th::blend(th::kSignalOk, th::kBgTransportWell, 0.80);
                    borderCol = hovered ? th::kSignalOk : th::blend(th::kSignalOk, th::kBorderMuted, 0.45);
                    iconCol = th::kSignalOk;
                    textCol = th::kTextBright;
                }
            } else if (id == kPanic && !disabled) {
                topCol = hovered ? th::blend(th::kSignalDanger, th::kButtonHoverTop, 0.65) : th::kButtonTop;
                borderCol = hovered ? th::kSignalDanger : th::blend(th::kSignalDanger, th::kBorderMuted, 0.55);
                iconCol = th::kSignalDanger;
            } else if (id == kDeleteNode && !disabled) {
                topCol = hovered ? th::blend(th::kSignalDanger, th::kBgCanvas, 0.65) : th::kBgCanvasDeep;
                botCol = th::kBgCanvasDeep;
                borderCol = hovered ? th::kSignalDanger : th::blend(th::kSignalDanger, th::kBorderMuted, 0.45);
                textCol = th::kSignalDanger;
                iconCol = th::kSignalDanger;
            } else if (id == kSave && studio_.dirty() && !disabled) {
                borderCol = th::kAccentPrimary;
            }

            Gdiplus::LinearGradientBrush btnBg(
                Gdiplus::PointF(0.0f, 0.0f), Gdiplus::PointF(0.0f, float(h)),
                th::gdip(topCol), th::gdip(botCol));
            th::fillRoundedRect(g, 0.5f, 0.5f, float(w) - 1.0f, float(h) - 1.0f, radius, btnBg);

            if (!disabled && !pressed) {
                Gdiplus::Pen sheen(th::gdip(th::kHighlightSheen, 34), 1.0f);
                g.DrawLine(&sheen, radius, 1.2f, float(w) - radius, 1.2f);
            }
            Gdiplus::Pen border(th::gdip(borderCol, disabled ? 110 : 185), 1.0f);
            th::strokeRoundedRect(g, 0.5f, 0.5f, float(w) - 1.0f, float(h) - 1.0f, radius, border);

            wchar_t title[64]{};
            GetWindowTextW(dis->hwndItem, title, 64);

            Gdiplus::FontFamily fam(L"Microsoft YaHei UI");
            Gdiplus::Font f(&fam, float(upx(id == kDeleteNode ? 11 : 12)),
                            (id == kPlay ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular),
                            Gdiplus::UnitPixel);
            Gdiplus::StringFormat sf;
            sf.SetAlignment(Gdiplus::StringAlignmentCenter);
            sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);

            const bool hasGlyph = (id == kPlay || id == kStop || id == kPanic || id == kUndo ||
                                   id == kRedo || id == kFit || id == kDeleteNode);
            Gdiplus::SolidBrush tb(th::gdip(textCol));
            if (hasGlyph) {
                const float gsz = float(upx(id == kDeleteNode ? 9 : 11));
                const float gx = float(upx(12));
                drawButtonGlyph(g, id, gx, float(h) * 0.5f, gsz, iconCol);
                g.DrawString(title, -1, &f,
                             Gdiplus::RectF(gx + gsz * 0.65f, 0.0f, float(w) - (gx + gsz * 0.65f) - 4.0f, float(h)),
                             &sf, &tb);
            } else {
                g.DrawString(title, -1, &f, Gdiplus::RectF(0.0f, 0.0f, float(w), float(h)), &sf, &tb);
                if (id == kSave && studio_.dirty() && !disabled) {
                    Gdiplus::SolidBrush dot(th::gdip(th::kSignalWarn));
                    g.FillEllipse(&dot, float(w) - float(upx(9)), float(upx(4)), float(upx(5)), float(upx(5)));
                }
            }
        }
        BitBlt(dis->hDC, r.left, r.top, w, h, memDC, 0, 0, SRCCOPY);
        SelectObject(memDC, oldBmp);
        DeleteObject(bmp);
        DeleteDC(memDC);
    }

    void drawOwnerPaletteItem(const DRAWITEMSTRUCT* dis) {
        if (dis->itemID == UINT(-1)) return;
        const RECT& r = dis->rcItem;
        const int w = r.right - r.left, h = r.bottom - r.top;
        if (w <= 0 || h <= 0) return;

        const int type = int(dis->itemData);
        const auto* spec = tri::nodeSpec(type);
        const bool selected = (dis->itemState & ODS_SELECTED) != 0;
        const bool hovered = int(dis->itemID) == hoverPaletteRow_;

        HDC memDC = CreateCompatibleDC(dis->hDC);
        HBITMAP bmp = CreateCompatibleBitmap(dis->hDC, w, h);
        HGDIOBJ oldBmp = SelectObject(memDC, bmp);
        {
            Gdiplus::Graphics g(memDC);
            g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

            const th::Rgb base = (dis->itemID % 2 == 0) ? th::kBgSidebar : th::kBgSidebarAlt;
            Gdiplus::SolidBrush clearB(th::gdip(base));
            g.FillRectangle(&clearB, 0, 0, w, h);

            const float padX = float(upx(4)), padY = float(upx(2));
            const float rw = float(w) - padX * 2.0f, rh = float(h) - padY * 2.0f;
            if (selected || hovered) {
                Gdiplus::SolidBrush hi(th::gdip(selected ? th::kBgSurface : th::kBgPanelCard));
                th::fillRoundedRect(g, padX, padY, rw, rh, float(upx(6)), hi);
                if (selected) {
                    Gdiplus::Pen bd(th::gdip(th::kAccentPrimary, 200), 1.0f);
                    th::strokeRoundedRect(g, padX + 0.5f, padY + 0.5f, rw - 1.0f, rh - 1.0f, float(upx(6)), bd);
                }
            }

            const th::Rgb accent = th::categoryAccent(spec ? spec->category : nullptr);
            Gdiplus::SolidBrush stripe(th::gdip(accent, selected ? 255 : 200));
            th::fillRoundedRect(g, padX + float(upx(4)), padY + float(upx(5)),
                                float(upx(3)), rh - float(upx(10)), 1.5f, stripe);

            Gdiplus::FontFamily fam(L"Microsoft YaHei UI");
            Gdiplus::Font titleFont(&fam, float(upx(12)),
                                    selected ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular,
                                    Gdiplus::UnitPixel);
            Gdiplus::Font tagFont(&fam, float(upx(10)), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            Gdiplus::StringFormat sfL, sfC;
            sfL.SetAlignment(Gdiplus::StringAlignmentNear);
            sfL.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            sfL.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
            sfL.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
            sfC.SetAlignment(Gdiplus::StringAlignmentCenter);
            sfC.SetLineAlignment(Gdiplus::StringAlignmentCenter);

            const float tagW = float(upx(38)), tagH = float(upx(18));
            const float tagX = float(w) - padX - tagW - float(upx(5));
            const float tagY = (float(h) - tagH) * 0.5f;

            const std::wstring title = spec ? wide(spec->title ? spec->title : spec->key) : L"?";
            Gdiplus::SolidBrush tb(th::gdip(selected ? th::kTextBright : th::kTextPrimary));
            g.DrawString(title.c_str(), -1, &titleFont,
                         Gdiplus::RectF(padX + float(upx(13)), 0.0f,
                                        std::max(24.0f, tagX - (padX + float(upx(16)))), float(h)),
                         &sfL, &tb);

            Gdiplus::SolidBrush chipBg(th::gdip(selected ? th::blend(th::kBgSurface, th::kBgInput, 0.45) : th::kBgInput));
            th::fillRoundedRect(g, tagX, tagY, tagW, tagH, float(upx(5)), chipBg);
            Gdiplus::SolidBrush chipTxt(th::gdip(th::blend(accent, th::kTextPrimary, 0.35)));
            g.DrawString(th::shortCategoryTag(spec ? spec->category : nullptr), -1, &tagFont,
                         Gdiplus::RectF(tagX, tagY, tagW, tagH), &sfC, &chipTxt);
        }
        BitBlt(dis->hDC, r.left, r.top, w, h, memDC, 0, 0, SRCCOPY);
        SelectObject(memDC, oldBmp);
        DeleteObject(bmp);
        DeleteDC(memDC);
    }

    void drawOwnerComboItem(const DRAWITEMSTRUCT* dis) {
        const RECT& r = dis->rcItem;
        const int w = r.right - r.left, h = r.bottom - r.top;
        if (w <= 0 || h <= 0) return;

        const bool selected = (dis->itemState & ODS_SELECTED) != 0;
        const bool comboEdit = (dis->itemState & ODS_COMBOBOXEDIT) != 0;

        Gdiplus::Graphics g(dis->hDC);
        g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

        const th::Rgb bg = comboEdit ? th::kBgInput : (selected ? th::kBgSurface : th::kBgInput);
        Gdiplus::SolidBrush bgBrush(th::gdip(bg));
        g.FillRectangle(&bgBrush, r.left, r.top, w, h);

        if (dis->itemID != UINT(-1)) {
            const LRESULT len = SendMessageW(dis->hwndItem, CB_GETLBTEXTLEN, dis->itemID, 0);
            if (len > 0 && len < 512) {
                std::wstring text(size_t(len) + 1, L'\0');
                SendMessageW(dis->hwndItem, CB_GETLBTEXT, dis->itemID, reinterpret_cast<LPARAM>(text.data()));
                text.resize(size_t(len));
                Gdiplus::FontFamily fam(L"Microsoft YaHei UI");
                Gdiplus::Font f(&fam, float(upx(12)), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
                Gdiplus::StringFormat sf;
                sf.SetAlignment(Gdiplus::StringAlignmentNear);
                sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
                sf.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
                sf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
                Gdiplus::SolidBrush tb(th::gdip(selected && !comboEdit ? th::kAccentBright : th::kTextPrimary));
                g.DrawString(text.c_str(), -1, &f,
                             Gdiplus::RectF(float(r.left + upx(6)), float(r.top),
                                            std::max(10.0f, float(w - upx(10))), float(h)),
                             &sf, &tb);
            }
        }
    }

    // -----------------------------------------------------------------------
    // Layout Controls
    // -----------------------------------------------------------------------
    void layoutControls() {
        RECT rect{};
        GetClientRect(window_, &rect);
        const int cw = rect.right - rect.left;
        const int ch = rect.bottom - rect.top;
        if (cw <= 0 || ch <= 0) return;

        const double prevScale = uiScale_;
        updateScaleForClient(cw);
        if (std::abs(uiScale_ - prevScale) > 0.04) updateFont();

        const int thH = toolbarHeight();
        const int sh = statusHeight();
        const int lw = leftWidth(cw);
        const int pad = upx(12);

        // Top toolbar controls
        const int btnH = upx(30);
        const int btnY = (thH - btnH) / 2;
        int x = upx(166); // Reserve room for Soundnet 3.0 brand emblem

        auto placeBtn = [&](HWND b, int w) {
            MoveWindow(b, x, btnY, w, btnH, TRUE);
            x += w + upx(5);
        };
        placeBtn(newButton_, upx(50));
        placeBtn(openButton_, upx(50));
        placeBtn(saveButton_, upx(50));
        placeBtn(saveAsButton_, upx(62));

        x += upx(10);
        placeBtn(undoButton_, upx(62));
        placeBtn(redoButton_, upx(62));

        // Transport capsule (Play / Stop / Panic + status telemetry readout)
        x += upx(12);
        const int wellPad = upx(4);
        const int wellLeft = x;
        x += wellPad;
        const int tBtnH = upx(28);
        const int tBtnY = (thH - tBtnH) / 2;
        MoveWindow(playButton_, x, tBtnY, upx(62), tBtnH, TRUE);
        x += upx(66);
        MoveWindow(stopButton_, x, tBtnY, upx(62), tBtnH, TRUE);
        x += upx(66);
        MoveWindow(panicButton_, x, tBtnY, upx(62), tBtnH, TRUE);
        x += upx(64);

        const int badgeW = upx(108);
        const int fitW = upx(86);
        if (x + badgeW + wellPad + fitW + pad * 2 <= cw) {
            transportBadgeRect_ = {x + upx(4), tBtnY, x + badgeW, tBtnY + tBtnH};
            x += badgeW + wellPad;
        } else {
            transportBadgeRect_ = {};
            x += wellPad;
        }
        transportWellRect_ = {wellLeft, btnY - upx(3), x, btnY + btnH + upx(3)};

        // Right-aligned Fit Canvas button
        const int fitX = std::max(x + upx(8), cw - pad - fitW);
        MoveWindow(fitButton_, fitX, btnY, fitW, btnH, TRUE);

        // Left sidebar controls
        const int searchTop = thH + upx(38);
        const int searchH = upx(30);
        searchBoxRect_ = {pad, searchTop, lw - pad, searchTop + searchH};
        MoveWindow(search_, searchBoxRect_.left + upx(24), searchBoxRect_.top + upx(6),
                   std::max(upx(40), int(searchBoxRect_.right - searchBoxRect_.left) - upx(30)),
                   searchH - upx(12), TRUE);

        // Category filter pills row
        const int catTop = searchBoxRect_.bottom + upx(8);
        const int catH = upx(24);
        const int catGap = upx(4);
        const int totalCatW = lw - pad * 2;
        const int pillW = std::max(upx(28), (totalCatW - catGap * int(kCategoryTabs.size() - 1)) / int(kCategoryTabs.size()));
        int cx = pad;
        for (size_t i = 0; i < kCategoryTabs.size(); ++i) {
            const int pw = (i + 1 == kCategoryTabs.size()) ? (lw - pad - cx) : pillW;
            categoryRects_[i] = {cx, catTop, cx + pw, catTop + catH};
            cx += pw + catGap;
        }

        // Palette ListBox (align inner height to whole rows so the bottom edge never clips half a row)
        const int palTop = catTop + catH + upx(8);
        const int maxPalH = std::max(upx(60), ch - sh - upx(26) - palTop);
        const int rowH = std::max(1, upx(32));
        const int snappedPalH = std::max(rowH, ((maxPalH - 2) / rowH) * rowH) + 2;
        const int palBottom = palTop + snappedPalH;
        paletteFrameRect_ = {pad, palTop, lw - pad, palBottom};
        MoveWindow(palette_, paletteFrameRect_.left + 1, paletteFrameRect_.top + 1,
                   std::max(upx(40), int(paletteFrameRect_.right - paletteFrameRect_.left) - 2),
                   std::max(upx(40), int(paletteFrameRect_.bottom - paletteFrameRect_.top) - 2), TRUE);

        // Status control kept hidden (painted cleanly via GDI+ on status rail)
        ShowWindow(status_, SW_HIDE);
        layoutInspector();
    }

    bool chooseProject(bool save, std::filesystem::path& result) {
        std::vector<wchar_t> path(32768);
        if (save) {
            const auto initial = studio_.path().empty() ? std::wstring(L"Soundnet.json") : studio_.path().wstring();
            if (initial.size() < path.size()) std::copy(initial.begin(), initial.end(), path.begin());
        }
        OPENFILENAMEW dialog{};
        dialog.lStructSize = sizeof(dialog);
        dialog.hwndOwner = window_;
        dialog.lpstrFilter = L"Soundnet 工程 (*.json)\0*.json\0所有文件 (*.*)\0*.*\0";
        dialog.lpstrDefExt = L"json";
        dialog.lpstrFile = path.data();
        dialog.nMaxFile = DWORD(path.size());
        dialog.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
        std::wstring folder;
        if (save && studio_.path().empty()) {
            for (const auto& item : studio_.graph().nodes) {
                const auto* spec = tri::nodeSpec(item.type);
                if (!spec || spec->environmentRole != tri::EnvironmentRole::ProjectSettings) continue;
                const auto found = item.texts.find("project.folder");
                if (found != item.texts.end() && !found->second.empty()) {
                    folder = wide(found->second);
                    dialog.lpstrInitialDir = folder.c_str();
                }
            }
        }
        if (!(save ? GetSaveFileNameW(&dialog) : GetOpenFileNameW(&dialog))) {
            if (CommDlgExtendedError()) setStatus("Windows 无法打开文件对话框。", true);
            return false;
        }
        result = path.data();
        return true;
    }

    bool saveProject(bool saveAs = false) {
        if (!commitField(GetFocus())) return false;
        auto path = studio_.path();
        if ((saveAs || path.empty()) && !chooseProject(true, path)) return false;
        std::string why;
        if (!studio_.saveProject(path, why)) { setStatus(why, true); return false; }
        refreshInspector();
        setStatus("工程已保存");
        return true;
    }

    bool confirmChanges() {
        if (!commitField(GetFocus())) return false;
        if (!studio_.dirty()) return true;
        const int choice = MessageBoxW(window_, L"工程有未保存的更改。是否保存？", L"Soundnet Studio",
                                       MB_YESNOCANCEL | MB_ICONWARNING);
        return choice == IDNO || (choice == IDYES && saveProject());
    }

    bool changeProject(bool open, std::filesystem::path path = {}) {
        if (open && !localProject(path)) {
            setStatus("请选择单个本地 .json 工程文件。", true);
            return false;
        }
        if (!confirmChanges()) return false;
        std::string why;
        if (!(open ? studio_.openProject(path, why) : studio_.newProject(why))) { setStatus(why, true); return false; }
        if (open) fitCanvas();
        else { zoom_ = 1.0; panX_ = panY_ = 0.0; }
        refreshInspector();
        setStatus(open ? "工程已打开" : "已新建工程");
        invalidateCanvas();
        return true;
    }

    void addSelectedPalette() {
        const auto selection = SendMessageW(palette_, LB_GETCURSEL, 0, 0);
        if (selection == LB_ERR) return;
        const auto* spec = tri::nodeSpec(int(SendMessageW(palette_, LB_GETITEMDATA, selection, 0)));
        if (!spec) return;
        const auto rect = canvasRect();
        float x = float((rect.right - rect.left - 2 * upx(20)) / (2.0 * scale()) - panX_ - kCardWidth * 0.5);
        float y = float((rect.bottom - rect.top - upx(kZoneHeaderDp + 24)) / (2.0 * scale()) - panY_ - 40.0);
        for (int offset = 0; offset < 8; ++offset) {
            bool occupied = false;
            for (const auto& item : studio_.graph().nodes)
                if (std::abs(item.x - x) < 18.0f && std::abs(item.y - y) < 18.0f) { occupied = true; break; }
            if (!occupied) break;
            x += 24.0f;
            y += 24.0f;
        }
        std::string why;
        tri::InstanceID added = 0;
        if (!studio_.addNode(spec->key, added, x, y, why)) { setStatus(why, true); return; }
        SetFocus(window_);
        refreshInspector();
        setStatus("节点已添加");
        invalidateCanvas();
    }

    void cancelDrag() {
        cableStart_ = {};
        movingNode_ = 0;
        panning_ = false;
        draggingSlider_ = -1;
        if (GetCapture() == window_) ReleaseCapture();
        invalidateCanvas();
        invalidateInspector();
    }

    void finishDrag(POINT point) {
        if (GetCapture() != window_) return;
        mouse_ = point;
        if (draggingSlider_ >= 0) {
            updateSliderAt(draggingSlider_, point.x);
            draggingSlider_ = -1;
            ReleaseCapture();
            setStatus("参数已更新");
            return;
        }
        const auto start = cableStart_;
        const auto moving = movingNode_;
        cancelDrag();
        std::string why;
        if (start) {
            const auto canvas = canvasRect();
            if (!PtInRect(&canvas, point)) return;
            const auto end = portAt(point);
            if (!end || start.output == end.output) return;
            const auto& source = start.output ? start : end;
            const auto& target = start.output ? end : start;
            if (!studio_.connect(source.node, source.id, target.node, target.id, why)) setStatus(why, true);
            else setStatus("连接已更新");
        } else if (const auto* item = node(moving)) {
            const double x = item->x + (mouse_.x - anchor_.x) / scale();
            const double y = item->y + (mouse_.y - anchor_.y) / scale();
            if (!studio_.moveNode(moving, float(x), float(y), why)) setStatus(why, true);
            else refreshTitle();
        }
    }

    void handleWheel(WPARAM wParam, LPARAM lParam) {
        if (GetCapture() == window_) return;
        POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ScreenToClient(window_, &point);
        const auto rect = canvasRect();
        const auto delta = GET_WHEEL_DELTA_WPARAM(wParam);
        if (point.x >= rect.right && IsWindowVisible(scroll_)) {
            firstField_ += delta > 0 ? -2 : 2;
            layoutInspector();
            return;
        }
        if (!PtInRect(&rect, point)) return;
        const double oldScale = scale();
        zoom_ = std::clamp(zoom_ * std::pow(1.1, double(delta) / WHEEL_DELTA), kMinZoom, kMaxZoom);
        const double factor = 1.0 / scale() - 1.0 / oldScale;
        panX_ += (point.x - rect.left - upx(20)) * factor;
        panY_ += (point.y - rect.top - upx(kZoneHeaderDp + 14)) * factor;
        invalidateCanvas();
        invalidateStatusBar();
    }

    void command(int id) {
        std::string why;
        switch (id) {
            case kNew: changeProject(false); break;
            case kOpen: {
                std::filesystem::path path;
                if (chooseProject(false, path)) changeProject(true, path);
                break;
            }
            case kFit: fitCanvas(); break;
            case kSave: case kSaveAs: saveProject(id == kSaveAs); break;
            case kPlay:
                if (!studio_.start(why)) setStatus(why, true);
                else {
                    setStatus("播放中 · WASAPI " + std::to_string(int(studio_.sampleRate())) + " Hz");
                    invalidateCanvas();
                }
                break;
            case kStop:
                studio_.stop();
                setStatus("已停止");
                invalidateCanvas();
                break;
            case kPanic:
                studio_.panic();
                setStatus("已急停");
                invalidateCanvas();
                break;
            case kDeleteNode:
                if (studio_.selected()) {
                    cancelDrag();
                    if (!studio_.removeNode(studio_.selected(), why)) setStatus(why, true);
                    else { refreshInspector(); setStatus("节点已删除"); invalidateCanvas(); }
                }
                break;
            case kUndo: case kRedo:
                if (!commitField(GetFocus())) break;
                if (!(id == kUndo ? studio_.undo(why) : studio_.redo(why))) setStatus(why);
                else {
                    refreshInspector();
                    setStatus(id == kUndo ? "已撤销" : "已重做");
                    invalidateCanvas();
                }
                break;
        }
    }

    HWND button(const wchar_t* title, int id) {
        HWND b = CreateWindowW(L"BUTTON", title, WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                               0, 0, 0, 0, window_, HMENU(INT_PTR(id)), instance_, nullptr);
        installHoverTracking(b);
        return b;
    }

    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam) {
        switch (message) {
            case WM_CREATE: {
                INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_STANDARD_CLASSES};
                InitCommonControlsEx(&controls);
                inputBrush_ = CreateSolidBrush(th::colorRef(th::kBgInput));
                inputReadOnlyBrush_ = CreateSolidBrush(th::colorRef(th::kBgInputReadOnly));
                sidebarBrush_ = CreateSolidBrush(th::colorRef(th::kBgSidebar));
                panelCardBrush_ = CreateSolidBrush(th::colorRef(th::kBgPanelCard));

                iconSmall_ = createStudioIcon(24);
                iconLarge_ = createStudioIcon(48);
                if (iconSmall_) SendMessageW(window_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(iconSmall_));
                if (iconLarge_) SendMessageW(window_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(iconLarge_));
                applyWindowTheme();

                newButton_ = button(L"新建", kNew);
                openButton_ = button(L"打开", kOpen);
                saveButton_ = button(L"保存", kSave);
                saveAsButton_ = button(L"另存为", kSaveAs);
                undoButton_ = button(L"撤销", kUndo);
                redoButton_ = button(L"重做", kRedo);
                fitButton_ = button(L"适配画布", kFit);
                playButton_ = button(L"播放", kPlay);
                stopButton_ = button(L"停止", kStop);
                panicButton_ = button(L"急停", kPanic);
                deleteButton_ = button(L"删除", kDeleteNode);
                ShowWindow(deleteButton_, SW_HIDE);

                search_ = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                          0, 0, 0, 0, window_, HMENU(INT_PTR(kSearch)), instance_, nullptr);
                SendMessageW(search_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"搜索节点或 key…"));
                SetWindowTheme(search_, L"DarkMode_Explorer", nullptr);

                palette_ = CreateWindowExW(0, L"LISTBOX", L"",
                                           WS_CHILD | WS_VISIBLE | LBS_NOTIFY | LBS_OWNERDRAWFIXED |
                                           LBS_HASSTRINGS | WS_VSCROLL | LBS_NOINTEGRALHEIGHT,
                                           0, 0, 0, 0, window_, HMENU(INT_PTR(kPalette)), instance_, nullptr);
                SetWindowTheme(palette_, L"DarkMode_Explorer", nullptr);
                installHoverTracking(palette_);

                status_ = CreateWindowW(L"STATIC", L"就绪", WS_CHILD | SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS,
                                        0, 0, 0, 0, window_, HMENU(INT_PTR(kStatus)), instance_, nullptr);
                inspectorTitle_ = CreateWindowW(L"STATIC", L"", WS_CHILD | SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS,
                                                0, 0, 0, 0, window_, nullptr, instance_, nullptr);
                scroll_ = CreateWindowW(L"SCROLLBAR", L"", WS_CHILD | SBS_VERT,
                                        0, 0, 0, 0, window_, HMENU(INT_PTR(kScroll)), instance_, nullptr);
                SetWindowTheme(scroll_, L"DarkMode_Explorer", nullptr);
                if (!search_ || !palette_ || !status_ || !inspectorTitle_ || !scroll_) return -1;

                updateFont();
                refreshPalette();
                refreshInspector();
                layoutControls();
                setStatus(studio_.diagnostic());
                SetTimer(window_, kTimer, 250, nullptr);
                return 0;
            }
            case WM_MEASUREITEM: {
                auto* mis = reinterpret_cast<MEASUREITEMSTRUCT*>(lParam);
                if (mis->CtlID == kPalette) {
                    mis->itemHeight = UINT(upx(32));
                    return TRUE;
                }
                if (mis->CtlID >= kFieldStart) {
                    mis->itemHeight = UINT(upx(22));
                    return TRUE;
                }
                break;
            }
            case WM_DRAWITEM: {
                const auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
                if (dis->CtlType == ODT_BUTTON) { drawOwnerButton(dis); return TRUE; }
                if (dis->CtlType == ODT_LISTBOX && dis->CtlID == kPalette) { drawOwnerPaletteItem(dis); return TRUE; }
                if (dis->CtlType == ODT_COMBOBOX) { drawOwnerComboItem(dis); return TRUE; }
                break;
            }
            case WM_CTLCOLOREDIT: {
                HDC hdc = reinterpret_cast<HDC>(wParam);
                HWND ctrl = reinterpret_cast<HWND>(lParam);
                bool readOnly = false;
                for (const auto& f : fields_) if (f.edit == ctrl) { readOnly = f.readOnly; break; }
                SetTextColor(hdc, th::colorRef(readOnly ? th::kTextMuted : th::kTextPrimary));
                SetBkColor(hdc, th::colorRef(readOnly ? th::kBgInputReadOnly : th::kBgInput));
                return reinterpret_cast<LRESULT>(readOnly ? inputReadOnlyBrush_ : inputBrush_);
            }
            case WM_CTLCOLORLISTBOX: {
                HDC hdc = reinterpret_cast<HDC>(wParam);
                HWND ctrl = reinterpret_cast<HWND>(lParam);
                if (ctrl == palette_) {
                    SetTextColor(hdc, th::colorRef(th::kTextPrimary));
                    SetBkColor(hdc, th::colorRef(th::kBgSidebar));
                    return reinterpret_cast<LRESULT>(sidebarBrush_);
                }
                SetTextColor(hdc, th::colorRef(th::kTextPrimary));
                SetBkColor(hdc, th::colorRef(th::kBgInput));
                return reinterpret_cast<LRESULT>(inputBrush_);
            }
            case WM_CTLCOLORSTATIC: {
                HDC hdc = reinterpret_cast<HDC>(wParam);
                HWND ctrl = reinterpret_cast<HWND>(lParam);
                // Read-only EDIT controls send WM_CTLCOLORSTATIC in Win32!
                for (const auto& f : fields_) {
                    if (f.edit == ctrl) {
                        SetTextColor(hdc, th::colorRef(th::kTextMuted));
                        SetBkColor(hdc, th::colorRef(th::kBgInputReadOnly));
                        return reinterpret_cast<LRESULT>(inputReadOnlyBrush_);
                    }
                }
                SetTextColor(hdc, th::colorRef(th::kTextPrimary));
                SetBkColor(hdc, th::colorRef(th::kBgSidebar));
                return reinterpret_cast<LRESULT>(sidebarBrush_);
            }
            case WM_GETMINMAXINFO: {
                auto* limits = reinterpret_cast<MINMAXINFO*>(lParam);
                limits->ptMinTrackSize = {px(840), px(480)};
                return 0;
            }
            case WM_DPICHANGED: {
                const auto* rect = reinterpret_cast<RECT*>(lParam);
                updateFont();
                SetWindowPos(window_, nullptr, rect->left, rect->top,
                             rect->right - rect->left, rect->bottom - rect->top,
                             SWP_NOACTIVATE | SWP_NOZORDER);
                layoutControls();
                return 0;
            }
            case WM_SIZE:
                if (wParam != SIZE_MINIMIZED && search_) {
                    layoutControls();
                    InvalidateRect(window_, nullptr, FALSE);
                }
                return 0;
            case WM_TIMER:
                if (wParam == kTimer && studio_.playing()) {
                    std::string why;
                    if (!studio_.pollPlayback(why)) setStatus(why, true);
                }
                return 0;
            case WM_PAINT: paint(); return 0;
            case WM_ERASEBKGND: return 1;
            case WM_LBUTTONDOWN: {
                mouse_ = anchor_ = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};

                // Sidebar category filter pills
                for (size_t i = 0; i < categoryRects_.size(); ++i) {
                    if (PtInRect(&categoryRects_[i], mouse_)) {
                        if (categoryFilter_ != int(i)) {
                            categoryFilter_ = int(i);
                            refreshPalette();
                        }
                        return 0;
                    }
                }

                // Inspector inline parameter sliders
                for (size_t i = 0; i < fields_.size(); ++i) {
                    if (fields_[i].visible && fields_[i].hasSlider) {
                        RECT hit = fields_[i].sliderRect;
                        InflateRect(&hit, upx(4), upx(6));
                        if (PtInRect(&hit, mouse_)) {
                            SetFocus(window_);
                            draggingSlider_ = int(i);
                            SetCapture(window_);
                            updateSliderAt(draggingSlider_, mouse_.x);
                            return 0;
                        }
                    }
                }

                const auto rect = canvasRect();
                if (!PtInRect(&rect, mouse_)) break;

                // Floating canvas HUD controls
                const auto hud = canvasHudAt(mouse_);
                if (hud != CanvasHudHit::None) {
                    if (hud == CanvasHudHit::ZoomOut) zoomBy(1.0 / 1.18);
                    else if (hud == CanvasHudHit::ZoomIn) zoomBy(1.18);
                    else if (hud == CanvasHudHit::Fit) fitCanvas();
                    return 0;
                }

                SetFocus(window_);
                cableStart_ = portAt(mouse_);
                if (!cableStart_) {
                    movingNode_ = nodeAt(mouse_);
                    select(movingNode_);
                    panning_ = (movingNode_ == 0);
                }
                SetCapture(window_);
                return 0;
            }
            case WM_MOUSEMOVE: {
                const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
                if (GetCapture() == window_) {
                    if (draggingSlider_ >= 0) {
                        mouse_ = point;
                        updateSliderAt(draggingSlider_, point.x);
                        return 0;
                    }
                    if (panning_) {
                        panX_ += (point.x - mouse_.x) / scale();
                        panY_ += (point.y - mouse_.y) / scale();
                    }
                    mouse_ = point;
                    if (cableStart_) hoverPort_ = portAt(point);
                    invalidateCanvas();
                    return 0;
                }

                // Hover tracking for category pills & canvas elements
                int newCat = -1;
                for (size_t i = 0; i < categoryRects_.size(); ++i) {
                    if (PtInRect(&categoryRects_[i], point)) { newCat = int(i); break; }
                }
                if (newCat != hoverCategory_) {
                    hoverCategory_ = newCat;
                    invalidateSidebarHeader();
                }

                const RECT rect = canvasRect();
                if (PtInRect(&rect, point)) {
                    const auto newHud = canvasHudAt(point);
                    const PortHit newPort = (newHud == CanvasHudHit::None) ? portAt(point) : PortHit{};
                    const tri::InstanceID newNode = (newHud == CanvasHudHit::None && !newPort) ? nodeAt(point) : 0;
                    if (newHud != hoverHud_ || newPort != hoverPort_ || newNode != hoverNode_) {
                        hoverHud_ = newHud;
                        hoverPort_ = newPort;
                        hoverNode_ = newNode;
                        invalidateCanvas();
                    }
                } else if (hoverHud_ != CanvasHudHit::None || hoverPort_ || hoverNode_) {
                    hoverHud_ = CanvasHudHit::None;
                    hoverPort_ = {};
                    hoverNode_ = 0;
                    invalidateCanvas();
                }
                return 0;
            }
            case WM_LBUTTONUP: finishDrag({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}); return 0;
            case WM_CAPTURECHANGED: case WM_CANCELMODE: cancelDrag(); return 0;
            case WM_RBUTTONUP: {
                const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
                const auto rect = canvasRect();
                if (!PtInRect(&rect, point)) break;
                const auto port = portAt(point);
                if (port && !port.output) {
                    std::string why;
                    if (!studio_.disconnect(port.node, port.id, why)) setStatus(why);
                    else { setStatus("已断开该输入端的连线"); invalidateCanvas(); }
                }
                return 0;
            }
            case WM_MOUSEWHEEL: handleWheel(wParam, lParam); return 0;
            case WM_DROPFILES:
                cancelDrag();
                changeProject(true, droppedProject(reinterpret_cast<HDROP>(wParam)));
                return 0;
            case WM_VSCROLL:
                if (reinterpret_cast<HWND>(lParam) == scroll_) {
                    switch (LOWORD(wParam)) {
                        case SB_LINEUP: --firstField_; break;
                        case SB_LINEDOWN: ++firstField_; break;
                        case SB_PAGEUP: firstField_ -= 4; break;
                        case SB_PAGEDOWN: firstField_ += 4; break;
                        case SB_THUMBPOSITION: case SB_THUMBTRACK: firstField_ = HIWORD(wParam); break;
                    }
                    layoutInspector();
                }
                return 0;
            case WM_KEYDOWN:
                if (wParam == VK_ESCAPE) { cancelDrag(); return 0; }
                if (wParam == VK_HOME) { cancelDrag(); fitCanvas(); return 0; }
                if (wParam == VK_DELETE && studio_.selected()) { command(kDeleteNode); return 0; }
                if (wParam == VK_SPACE) { command(studio_.playing() ? kStop : kPlay); return 0; }
                break;
            case WM_COMMAND: {
                const int id = LOWORD(wParam), code = HIWORD(wParam);
                if (id == kSearch && (code == EN_CHANGE || code == EN_SETFOCUS || code == EN_KILLFOCUS)) {
                    if (code == EN_CHANGE) refreshPalette();
                    invalidateSidebarHeader();
                    return 0;
                }
                if (id == kPalette && code == LBN_DBLCLK) { addSelectedPalette(); return 0; }
                if (id >= kFieldStart) {
                    if (code == EN_SETFOCUS) { invalidateInspector(); return 0; }
                    if (code == EN_KILLFOCUS || code == CBN_SELCHANGE) {
                        commitField(reinterpret_cast<HWND>(lParam));
                        invalidateInspector();
                        return 0;
                    }
                }
                if (((id >= kNew && id <= kRedo) || id == kFit || id == kDeleteNode) && code == BN_CLICKED) {
                    command(id);
                    return 0;
                }
                break;
            }
            case WM_CLOSE:
                cancelDrag();
                if (confirmChanges()) DestroyWindow(window_);
                return 0;
            case WM_DESTROY:
                KillTimer(window_, kTimer);
                studio_.stop();
                PostQuitMessage(0);
                return 0;
        }
        return DefWindowProcW(window_, message, wParam, lParam);
    }

public:
    explicit StudioWindow(HINSTANCE instance) : instance_(instance) {}
    ~StudioWindow() {
        if (font_) DeleteObject(font_);
        if (fontSmall_) DeleteObject(fontSmall_);
        if (fontBold_) DeleteObject(fontBold_);
        if (inputBrush_) DeleteObject(inputBrush_);
        if (inputReadOnlyBrush_) DeleteObject(inputReadOnlyBrush_);
        if (sidebarBrush_) DeleteObject(sidebarBrush_);
        if (panelCardBrush_) DeleteObject(panelCardBrush_);
        if (iconSmall_) DestroyIcon(iconSmall_);
        if (iconLarge_) DestroyIcon(iconLarge_);
    }

    bool shortcut(const MSG& message) {
        if (message.message != WM_KEYDOWN) return false;
        const auto key = message.wParam;
        if (GetKeyState(VK_CONTROL) & 0x8000) {
            const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            int id = 0;
            if (key == 'N') id = kNew;
            if (key == 'O') id = kOpen;
            if (key == 'S') id = shift ? kSaveAs : kSave;
            if (key == 'Z' || key == 'Y') {
                if (message.hwnd == search_ || GetDlgCtrlID(message.hwnd) >= kFieldStart) return false;
                id = (key == 'Y' || shift) ? kRedo : kUndo;
            }
            if (id) { cancelDrag(); command(id); return true; }
        }
        if (key == VK_RETURN && message.hwnd == palette_) { addSelectedPalette(); return true; }
        for (const auto& field : fields_) if (field.edit == message.hwnd && !field.choices) {
            if (key == VK_ESCAPE) {
                SetWindowTextW(field.edit, field.initial.c_str());
                SetFocus(window_);
                return true;
            }
            if (key == VK_RETURN && !field.multiline) { SetFocus(window_); return true; }
        }
        return false;
    }

    bool create(bool visible) {
        WNDCLASSEXW klass{};
        klass.cbSize = sizeof(klass);
        klass.hInstance = instance_;
        klass.lpfnWndProc = windowProc;
        klass.lpszClassName = kWindowClass;
        klass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        klass.hbrBackground = nullptr;
        klass.style = CS_HREDRAW | CS_VREDRAW;
        if (!RegisterClassExW(&klass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
        dpi_ = GetDpiForSystem();
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        const LONG initW = std::min<LONG>(px(1440), work.right - work.left);
        const LONG initH = std::min<LONG>(px(860), work.bottom - work.top);
        window_ = CreateWindowExW(WS_EX_ACCEPTFILES, kWindowClass, L"Soundnet Studio",
                                  WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                  CW_USEDEFAULT, CW_USEDEFAULT, initW, initH,
                                  nullptr, nullptr, instance_, this);
        if (!window_) return false;
        if (visible) { ShowWindow(window_, SW_SHOW); UpdateWindow(window_); }
        return true;
    }

    bool openFile(const std::filesystem::path& path) {
        return changeProject(true, path);
    }

    bool testProjectDrop(const std::filesystem::path& path) {
        if (!openFile(path)) return false;
        const auto expected = studio_.path();
        if (!changeProject(false)) return false;
        const auto& name = expected.native();
        auto block = GlobalAlloc(GHND, sizeof(DROPFILES) + (name.size() + 2) * sizeof(wchar_t));
        if (!block) return false;
        auto* drop = static_cast<DROPFILES*>(GlobalLock(block));
        if (!drop) { GlobalFree(block); return false; }
        drop->pFiles = sizeof(DROPFILES);
        drop->fWide = TRUE;
        std::copy(name.begin(), name.end(), reinterpret_cast<wchar_t*>(drop + 1));
        GlobalUnlock(block);
        SendMessageW(window_, WM_DROPFILES, reinterpret_cast<WPARAM>(block), 0);
        if (studio_.path() != expected || studio_.dirty()) return false;
        if (zoom_ > kMinZoom) {
            const auto rect = canvasRect();
            for (const auto& item : studio_.graph().nodes) {
                const auto card = nodeRect(item);
                if (card.left < rect.left || card.top < rect.top ||
                    card.right > rect.right || card.bottom > rect.bottom) return false;
            }
        }
        return true;
    }

    bool selfTest(const std::filesystem::path& path) {
        if (!create(false)) return false;
        if (!path.empty() && !testProjectDrop(path)) {
            DestroyWindow(window_);
            return false;
        }
        const auto count = studio_.graph().nodes.size();
        SetWindowTextW(search_, L"soundnet.noise");
        SendMessageW(palette_, LB_SETCURSEL, 0, 0);
        addSelectedPalette();
        bool ok = (!path.empty() || count >= 2) && studio_.graph().nodes.size() == count + 1 && fields_.size() >= 2;
        if (ok) {
            const auto* item = node(studio_.selected());
            const auto point = portPoint(*item, false, 0);
            ok = portAt(point).node == item->id && studio_.selfTest();
            const auto field = fields_.front();
            SetWindowTextW(field.edit, L"0.125");
            SendMessageW(field.edit, EM_SETMODIFY, TRUE, 0);
            ok = ok && commitField(field.edit) &&
                 tri::graphParamValue(*node(studio_.selected()), field.parameter) == 0.125f;
            command(kUndo);
            command(kUndo);
            ok = ok && !studio_.dirty() && studio_.graph().nodes.size() == count;
        }
        DestroyWindow(window_);
        return ok;
    }
};

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    GdiplusGuard gdiplus;
    int argc = 0;
    auto** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return 1;
    const bool check = argc > 1 && !wcscmp(argv[1], L"--self-test");
    const bool version = argc == 2 && !wcscmp(argv[1], L"--version");
    const int fileIndex = check ? 2 : 1;
    const std::filesystem::path path = argc > fileIndex ? argv[fileIndex] : L"";
    LocalFree(argv);
    if (version) return 0;
    if (argc > fileIndex + 1 || (argc > fileIndex && path.empty())) return 2;
    auto window = std::make_unique<StudioWindow>(instance);
    if (check) return window->selfTest(path) ? 0 : 1;
    if (!window->create(true)) return 1;
    if (!path.empty()) window->openFile(path);
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        if (window->shortcut(message)) continue;
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return int(message.wParam);
}
#else
int main() { return 0; }
#endif

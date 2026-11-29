#pragma once
#include "Node.hpp"
#include "../../platform/NodeEditor.h"

#ifdef SNInstanceEditor
#define SNVST3InstrumentPanel SNAUVST3InstrumentPanel
#define SNVST3SoundSheet SNAUVST3SoundSheet
#endif

namespace tri::nodes::vst3_instrument {
inline NSString* displayString(const std::string& value) {
    return [NSString stringWithUTF8String:value.c_str()] ?: @"";
}

inline KernelConfig editorConfig(NSDictionary* node) {
    KernelConfig config;
    NSDictionary* texts = node[@"texts"];
    for (NSString* key in texts)
        config.texts[key.UTF8String] = [texts[key] UTF8String] ?: "";
    return config;
}

inline void showError(const NodeEditorContext& context, NSWindow* window, const char* error) {
    if (!window) return;
    NSString* message = [NSString stringWithUTF8String:error] ?: @"VST3";
    const auto split = [message rangeOfString:@"\n"];
    NSAlert* alert = [NSAlert new];
    if (split.location != NSNotFound) {
        alert.messageText = context.text([message substringToIndex:split.location]);
        alert.informativeText = [message substringFromIndex:split.location + 1];
    } else alert.messageText = context.text(message);
    [alert addButtonWithTitle:context.text(@"好")];
    [alert beginSheetModalForWindow:window completionHandler:nil];
}

class EditorFrame final : public HostObject<sb::IPlugFrame, sb::IPlugFrame_iid, EditorFrame> {
    BOOL (^resize)(sb::IPlugView*, const sb::ViewRect&);
public:
    explicit EditorFrame(BOOL (^callback)(sb::IPlugView*, const sb::ViewRect&)) : resize(callback) {}
    sb::tresult PLUGIN_API resizeView(sb::IPlugView* view, sb::ViewRect* rect) override {
        if (!rect || !NSThread.isMainThread || !resize(view, *rect)) return sb::kResultFalse;
        return sb::kResultOk;
    }
};
}

@interface SNVST3SoundSheet : NSObject
-(void)openFor:(NSWindow*)owner context:(tri::NodeEditorContext)context;
@end

@implementation SNVST3SoundSheet {
    tri::NodeEditorContext _context;
    tri::KernelConfig _config;
    std::unique_ptr<tri::nodes::vst3_instrument::Plugin> _plugin;
    Steinberg::IPtr<Steinberg::IPlugView> _view;
    Steinberg::IPtr<tri::nodes::vst3_instrument::EditorFrame> _frame;
    NSPanel* _window;
    NSScrollView* _scroll;
    NSView* _container;
    NSTimer* _timer;
    BOOL _attached;
}
-(BOOL)resizeView:(Steinberg::IPlugView*)view to:(const Steinberg::ViewRect&)rect {
    if (view != _view.get()) return NO;
    const auto width = int64_t(rect.right) - rect.left, height = int64_t(rect.bottom) - rect.top;
    if (width < 1 || height < 1 || width > 16384 || height > 16384) return NO;
    if (NSEqualSizes(_container.frame.size, NSMakeSize(width, height))) return YES;
    const auto available = (_window.screen ?: NSScreen.mainScreen).visibleFrame.size;
    [_window setContentSize:NSMakeSize(std::clamp(CGFloat(width + 16), CGFloat(440), std::max(CGFloat(440), available.width - 64)),
        std::min(CGFloat(height + 83), std::max(CGFloat(240), available.height - 100)))];
    [_container setFrameSize:NSMakeSize(width, height)];
    if (_attached) {
        auto next = rect;
        _view->onSize(&next);
    }
    return YES;
}
-(void)closeEditor {
    [_timer invalidate]; _timer = nil;
    if (_attached) { _view->removed(); _attached = NO; }
    if (_view) _view->setFrame(nullptr);
    _view = nullptr;
    _frame = nullptr;
    _plugin.reset();
}
-(void)openFor:(NSWindow*)owner context:(tri::NodeEditorContext)context {
    namespace v = tri::nodes::vst3_instrument;
    _context = std::move(context);
    _config = v::editorConfig(_context.configuration);
    try {
        _plugin = v::Plugin::open(_config.text("bundle"), _config.text("class"), v::decode(_config), true);
        _plugin->prepare(48000, 128, true);
        _view = _plugin->editorView();
        v::require(_view && _view->isPlatformTypeSupported(Steinberg::kPlatformTypeNSView) == Steinberg::kResultOk,
            "该音源没有可用的 macOS 原生编辑器。");

        _window = [[NSPanel alloc] initWithContentRect:NSMakeRect(0,0,540,360)
            styleMask:NSWindowStyleMaskTitled backing:NSBackingStoreBuffered defer:NO];
        _window.title = v::displayString(_config.text("name"));
        NSView* content = _window.contentView;
        _scroll = [[NSScrollView alloc] initWithFrame:NSMakeRect(0, 66, 540, 294)];
        _scroll.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
        _scroll.hasVerticalScroller = YES;
        _scroll.hasHorizontalScroller = YES;
        _scroll.autohidesScrollers = YES;
        _container = [[NSView alloc] initWithFrame:NSZeroRect];
        _scroll.documentView = _container;
        [content addSubview:_scroll];

        auto* help = [NSTextField labelWithString:_context.text(@"音色将在应用后通过工程的 MIDI 连线发声。")];
        help.frame = NSMakeRect(16, 39, 508, 18);
        help.autoresizingMask = NSViewWidthSizable;
        help.textColor = NSColor.secondaryLabelColor;
        [content addSubview:help];
        auto* apply = [NSButton buttonWithTitle:_context.text(@"应用音色") target:self action:@selector(apply:)];
        apply.frame = NSMakeRect(406, 9, 118, 25);
        apply.autoresizingMask = NSViewMinXMargin;
        [content addSubview:apply];
        auto* cancel = [NSButton buttonWithTitle:_context.text(@"取消") target:self action:@selector(cancel:)];
        cancel.frame = NSMakeRect(288, 9, 110, 25);
        cancel.autoresizingMask = NSViewMinXMargin;
        cancel.keyEquivalent = @"\e";
        [content addSubview:cancel];

        __weak SNVST3SoundSheet* weak = self;
        _frame = Steinberg::owned(new v::EditorFrame(^BOOL(Steinberg::IPlugView* view, const Steinberg::ViewRect& size) {
            return [weak resizeView:view to:size];
        }));
        // Some views, including Kontakt, report their dimensions only
        // during attachment or after their native view has been created.
        const Steinberg::ViewRect fallback{0, 0, 524, 294};
        Steinberg::ViewRect rect{};
        if (_view->getSize(&rect) != Steinberg::kResultOk || ![self resizeView:_view to:rect])
            [self resizeView:_view to:fallback];
        _view->setFrame(_frame);
        v::require(_view->attached((__bridge void*)_container, Steinberg::kPlatformTypeNSView) == Steinberg::kResultOk,
            "该音源没有可用的 macOS 原生编辑器。");
        _attached = YES;
        if (_view->getSize(&rect) == Steinberg::kResultOk) [self resizeView:_view to:rect];
        [_scroll.contentView scrollToPoint:NSMakePoint(0, std::max(CGFloat(0), NSHeight(_container.frame) - NSHeight(_scroll.contentView.bounds)))];
        [_scroll reflectScrolledClipView:_scroll.contentView];
        [owner beginSheet:_window completionHandler:^(NSModalResponse response) { [self closeEditor]; }];
        _timer = [NSTimer timerWithTimeInterval:0.033 repeats:YES block:^(NSTimer* timer) {
            SNVST3SoundSheet* strong = weak;
            if (strong && strong->_plugin) strong->_plugin->tickEditor();
        }];
        [NSRunLoop.mainRunLoop addTimer:_timer forMode:NSRunLoopCommonModes];
    } catch (const std::exception& error) {
        [self closeEditor];
        v::showError(_context, owner, error.what());
    }
}
-(void)apply:(id)sender {
    namespace v = tri::nodes::vst3_instrument;
    NSWindow* owner = _window.sheetParent;
    if (!owner || !_context.commit) return;
    if (_context.isCurrent && !_context.isCurrent()) {
        const auto context = _context;
        [owner endSheet:_window];
        v::showError(context, owner, "此节点已改变，音色未应用。");
        return;
    }
    try {
        const auto state = v::encode(_plugin->savePreset());
        NSMutableDictionary* texts = [NSMutableDictionary dictionaryWithDictionary:_context.configuration[@"texts"]];
        for (size_t i = 0; i < v::stateKeys.size(); ++i) {
            NSString* key = @(v::stateKeys[i]);
            const auto offset = i * v::stateChunkBytes;
            if (offset < state.size()) texts[key] = v::displayString(state.substr(offset, v::stateChunkBytes));
            else [texts removeObjectForKey:key];
        }
        auto commit = _context.commit;
        [owner endSheet:_window];
        commit(@{@"texts":texts});
    } catch (const std::exception& error) {
        v::showError(_context, _window, error.what());
    }
}
-(void)cancel:(id)sender { [_window.sheetParent endSheet:_window]; }
@end

@interface SNVST3InstrumentPanel : NSView
-(instancetype)initWithContext:(tri::NodeEditorContext)context;
@end

@implementation SNVST3InstrumentPanel {
    tri::NodeEditorContext _context;
}
-(instancetype)initWithContext:(tri::NodeEditorContext)context {
    namespace v = tri::nodes::vst3_instrument;
    self = [super initWithFrame:NSMakeRect(0,0,270,99)];
    if (!self) return nil;
    _context = std::move(context);
    const auto config = v::editorConfig(_context.configuration);
    const auto& location = config.text("bundle");
    const bool installed = !location.empty() && !v::installedPath(location).empty();
    auto* label = [NSTextField labelWithString:location.empty() ? _context.text(@"尚未选择音源。") :
        v::displayString(config.text("name").empty() ? location.substr(location.find(':') + 1) : config.text("name"))];
    label.lineBreakMode = NSLineBreakByTruncatingTail;
    label.frame = NSMakeRect(0,72,270,20);
    if (!location.empty()) label.toolTip = v::displayString(location);
    [self addSubview:label];
    if (!location.empty() && !installed) {
        auto* status = [NSTextField wrappingLabelWithString:_context.text(@"在 VST3 安装目录中找不到插件。")];
        status.textColor = NSColor.secondaryLabelColor;
        status.font = [NSFont systemFontOfSize:11];
        status.frame = NSMakeRect(0,40,270,31);
        [self addSubview:status];
    } else self.frame = NSMakeRect(0,0,270,68);
    if (location.empty() || installed) label.frame = NSMakeRect(0,42,270,20);
    auto* choose = [NSButton buttonWithTitle:_context.text(@"选择 VST3…") target:self action:@selector(choose:)];
    choose.frame = NSMakeRect(0,4,132,27);
    [self addSubview:choose];
    auto* edit = [NSButton buttonWithTitle:_context.text(@"编辑音色…") target:self action:@selector(edit:)];
    edit.frame = NSMakeRect(138,4,132,27);
    edit.enabled = installed;
    [self addSubview:edit];
    return self;
}
-(void)showChoices:(NSArray<NSString*>*)items title:(NSString*)title choose:(void (^)(NSInteger))completion {
    NSAlert* alert = [NSAlert new];
    alert.messageText = _context.text(title);
    [alert addButtonWithTitle:_context.text(@"选择")];
    [alert addButtonWithTitle:_context.text(@"取消")];
    auto* popup = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(0,0,390,28) pullsDown:NO];
    [popup addItemsWithTitles:items];
    if (NSString* installed = _context.configuration[@"texts"][@"bundle"]) {
        NSString* clean = [[installed componentsSeparatedByString:@":"] lastObject];
        const auto index = [items indexOfObjectPassingTest:^BOOL(NSString* item, NSUInteger idx, BOOL* stop) {
            return [item hasPrefix:[clean stringByDeletingPathExtension]];
        }];
        if (index != NSNotFound) [popup selectItemAtIndex:NSInteger(index)];
    }
    alert.accessoryView = popup;
    [alert beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse response) {
        if (response == NSAlertFirstButtonReturn && popup.indexOfSelectedItem >= 0)
            completion(popup.indexOfSelectedItem);
    }];
}
-(void)selectLocation:(const std::string&)location instrument:(const tri::nodes::vst3_instrument::PluginClass&)info {
    namespace v = tri::nodes::vst3_instrument;
    if (!_context.commit || (_context.isCurrent && !_context.isCurrent())) return;
    try {
        {
            auto candidate = v::Plugin::open(location, info.id, {});
            candidate->prepare(48000, 128);
        }
        _context.commit(@{@"texts":@{@"bundle":v::displayString(location), @"class":v::displayString(info.id),
            @"name":v::displayString(info.name)}});
    } catch (const std::exception& error) {
        v::showError(_context, self.window, error.what());
    }
}
-(void)choose:(id)sender {
    namespace v = tri::nodes::vst3_instrument;
    if (!self.window || (_context.isCurrent && !_context.isCurrent())) return;
    const auto locations = v::installedLocations();
    if (locations.empty()) {
        v::showError(_context, self.window, "未找到已安装的 VST3 插件。");
        return;
    }
    NSMutableArray* names = [NSMutableArray arrayWithCapacity:locations.size()];
    for (const auto& location : locations) {
        const auto colon = location.find(':');
        NSString* relative = v::displayString(location.substr(colon + 1));
        [names addObject:[NSString stringWithFormat:@"%@  ·  %@", relative.stringByDeletingPathExtension,
            _context.text(location.substr(0, colon) == "user" ? @"用户" : @"系统")]];
    }
    [self showChoices:names title:@"选择已安装的 VST3 插件" choose:^(NSInteger selected) {
        if (_context.isCurrent && !_context.isCurrent()) return;
        const auto location = locations[size_t(selected)];
        try {
            const auto& classes = v::Module::installed(location).classes();
            v::require(!classes.empty(), "此插件没有可用的 VST3 音源类别。");
            if (classes.size() == 1) {
                [self selectLocation:location instrument:classes.front()];
                return;
            }
            NSMutableArray* titles = [NSMutableArray arrayWithCapacity:classes.size()];
            for (const auto& item : classes) {
                NSString* title = v::displayString(item.name);
                if ([titles containsObject:title])
                    title = [title stringByAppendingFormat:@" · %@",v::displayString(item.id)];
                [titles addObject:title];
            }
            [self showChoices:titles title:@"选择音源类别" choose:^(NSInteger index) {
                [self selectLocation:location instrument:v::Module::installed(location).classes()[size_t(index)]];
            }];
        } catch (const std::exception& error) {
            v::showError(_context, self.window, error.what());
        }
    }];
}
-(void)edit:(id)sender {
    if (!self.window || (_context.isCurrent && !_context.isCurrent())) return;
    auto* sheet = [SNVST3SoundSheet new];
    [sheet openFor:self.window context:_context];
}
@end

namespace tri::nodes::vst3_instrument {
inline NSView* editor(NodeEditorContext context) {
    return [[SNVST3InstrumentPanel alloc] initWithContext:std::move(context)];
}
}

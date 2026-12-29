#import <Cocoa/Cocoa.h>

#include "menu.h"
#include "profile.h"

@interface PekaCommands : NSObject
- (void)perform:(NSMenuItem*)item;
@end

@implementation PekaCommands
- (void)perform:(NSMenuItem*)item {
    command(static_cast<Action>(item.tag));
}
@end

// A button can arrive without a motion event, especially with accessibility input.
static bool SDLCALL buttonPosition(void*, SDL_Event* e) {
    if (!SDL_IsMainThread()) return true;
    static SDL_WindowID lastWindow = 0;
    static SDL_FPoint last{};
    if (e->type == SDL_EVENT_MOUSE_MOTION) {
        lastWindow = e->motion.windowID;
        last = {e->motion.x, e->motion.y};
        return true;
    }
    if (e->type != SDL_EVENT_MOUSE_BUTTON_DOWN && e->type != SDL_EVENT_MOUSE_BUTTON_UP) return true;
    NSEvent* source = NSApp.currentEvent;
    auto* window = SDL_GetWindowFromEvent(e);
    if (!window || SDL_GetWindowRelativeMouseMode(window)) return true;
    if (e->type == SDL_EVENT_MOUSE_BUTTON_UP && e->button.windowID == lastWindow &&
        source.type != NSEventTypeLeftMouseUp && source.type != NSEventTypeRightMouseUp &&
        source.type != NSEventTypeOtherMouseUp) {
        // Cocoa can reconcile a missed release during an unrelated event.
        e->button.x = last.x;
        e->button.y = last.y;
        return true;
    }
    if (!source.window) return true;
    void* native = SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, nullptr);
    if ((__bridge void*)source.window != native) return true;
    NSView* view = source.window.contentView;
    NSPoint pos = [view convertPoint:source.locationInWindow fromView:nil];
    e->button.x = pos.x;
    e->button.y = view.isFlipped ? pos.y : view.bounds.size.height - pos.y;
    lastWindow = e->button.windowID;
    last = {e->button.x, e->button.y};
    return true;
}

void nativeMenu(bool ru) {
    SDL_SetEventFilter(buttonPosition, nullptr);
    @autoreleasepool {
        static PekaCommands* target = [PekaCommands new];
        NSMenu* bar = NSApp.mainMenu;
        NSInteger index = 1;
        auto group = [&](NSString* title) {
            NSMenuItem* item = [[NSMenuItem alloc] initWithTitle:title action:nil keyEquivalent:@""];
            item.submenu = [[NSMenu alloc] initWithTitle:title];
            [bar insertItem:item atIndex:index++];
            return item.submenu;
        };
        auto add = [](NSMenu* menu, NSString* name, Action op, NSString* key = @"") {
            NSMenuItem* item = [menu addItemWithTitle:name action:@selector(perform:) keyEquivalent:key];
            item.target = target;
            item.tag = int(op);
        };
        NSMenu* pc = group(ru ? @"Компьютер" : @"Computer");
        add(pc, ru ? @"Компьютеры…" : @"Computers…", Action::Computers, @"1");
        add(pc, ru ? @"Новый…" : @"New…", Action::New, @"n");
        add(pc, ru ? @"Открыть…" : @"Open…", Action::Open, @"o");
        add(pc, ru ? @"Импортировать ZIP…" : @"Import ZIP…", Action::Import);
        add(pc, ru ? @"Дублировать…" : @"Duplicate…", Action::Duplicate);
        add(pc, ru ? @"Экспортировать…" : @"Export…", Action::Export);
        add(pc, ru ? @"Показать в Finder" : @"Show in Finder", Action::ShowFolder);
        [pc addItem:NSMenuItem.separatorItem];
        add(pc, ru ? @"Настроить…" : @"Configure…", Action::Hardware, @",");
        add(pc, ru ? @"Без ограничения скорости" : @"Uncap CPU", Action::Faster);
        [pc addItem:NSMenuItem.separatorItem];
        add(pc, ru ? @"Вставить текст" : @"Paste Text", Action::Paste);
        add(pc, ru ? @"Питание" : @"Power", Action::Power);
        add(pc, ru ? @"Перезапустить" : @"Reset", Action::Reset);
        add(pc, ru ? @"Закрыть окно" : @"Close Window", Action::CloseWindow, @"w");

        NSMenu* view = group(ru ? @"Вид" : @"View");
        add(view, ru ? @"По размеру окна" : @"Fit Window", Action::Fit);
        add(view, @"100%", Action::Actual);
        add(view, @"200%", Action::Double);
        add(view, @"300%", Action::Triple);
        add(view, ru ? @"На весь экран" : @"Full Screen", Action::Fullscreen);
        [view addItem:NSMenuItem.separatorItem];
        add(view, ru ? @"Второй монитор" : @"Second Display", Action::Second);
        add(view, ru ? @"Настройки экрана…" : @"Display Settings…", Action::Display);

        NSMenu* devices = group(ru ? @"Устройства" : @"Devices");
        if (!media().installer.empty())
            add(devices, [NSString stringWithFormat:ru ? @"Установочная дискета: %s" : @"Installer: %s",
                          media().name.c_str()], Action::Installer);
        add(devices, ru ? @"Чистая дискета" : @"Blank Floppy", Action::CreateFloppy);
        add(devices, ru ? @"Вставить образ…" : @"Insert Image…", Action::Insert);
        add(devices, ru ? @"Сохранить дискету…" : @"Save Floppy As…", Action::SaveFloppy);
        add(devices, ru ? @"Извлечь" : @"Eject", Action::Eject, @"e");
        [devices addItem:NSMenuItem.separatorItem];
        add(devices, @"USB 1…", Action::Usb1);
        add(devices, @"USB 2…", Action::Usb2);
        add(devices, ru ? @"Микрофон" : @"Microphone", Action::Microphone);
        add(devices, ru ? @"Выключить или включить звук" : @"Toggle Mute", Action::Mute);
        add(devices, ru ? @"Настройки устройств…" : @"Device Settings…", Action::Devices);
    }
}

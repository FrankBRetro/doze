/* Doze for the Mac: the window, the keyboard, the mouse, the speaker and the menus. The PC is behind pcrun.h.
   Copyright (C) 2027 Francis C Bullen. GPL-2.0-or-later: see ../LICENSE

   Doze [IMAGE [FOLDER]]   the hard disk of the PC, and a folder that is its drive D:. Without them: what was chosen last,
                           or WHITEIN.IMG and DRIVE_D beside Doze.app */
#import <Cocoa/Cocoa.h>
#import <QuartzCore/QuartzCore.h>
#import <AudioToolbox/AudioToolbox.h>
#import <Carbon/Carbon.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "pcrun.h"

/* ---- settings: a small text file. It is read before there is anything of Cocoa: the cores are made with fork() ---- */
static char image[1024], folder[1024];
static int memory = 64, processors = 4, card;
static const char *settings_file(void)
{
    static char b[1100];
    const char *home = getenv("HOME");
    snprintf(b, sizeof b, "%s/Library/Application Support/Doze", home ? home : "/tmp");
    mkdir(b, 0755);
    strlcat(b, "/doze.conf", sizeof b);
    return b;
}
static void load_settings(void)
{
    FILE *f = fopen(settings_file(), "r");
    char l[1100];
    while (f && fgets(l, sizeof l, f))
    {
        char *v = strchr(l, '=');
        l[strcspn(l, "\r\n")] = 0;
        if (!v)
        {
            continue;
        }
        *v++ = 0;
        if (!strcmp(l, "image"))
        {
            strlcpy(image, v, sizeof image);
        }
        else if (!strcmp(l, "folder"))
        {
            strlcpy(folder, v, sizeof folder);
        }
        else if (!strcmp(l, "memory"))
        {
            memory = atoi(v);
        }
        else if (!strcmp(l, "cores"))
        {
            processors = atoi(v);
        }
        else if (!strcmp(l, "card"))
        {
            card = atoi(v);
        }
    }
    if (f)
    {
        fclose(f);
    }
}
static void save_settings(void)
{
    FILE *f = fopen(settings_file(), "w");
    if (f)
    {
        fprintf(f, "image=%s\nfolder=%s\nmemory=%d\ncores=%d\ncard=%d\n", image, folder, memory, processors, card);
        fclose(f);
    }
}
static int there(const char *name)
{
    struct stat s;
    return *name && !stat(name, &s);
}
/* beside Doze.app, or in the folder above */
static void beside(const char *program, const char *name, char *to)
{
    char b[1024], *p;
    int up;
    strlcpy(b, program, sizeof b);
    p = strstr(b, ".app/");
    if (!p)
    {
        return;
    }
    *p = 0;
    for (up = 0; up < 2; up++)
    {
        p = strrchr(b, '/');
        if (!p)
        {
            return;
        }
        *p = 0;
        snprintf(to, 1024, "%s/%s", b, name);
        if (there(to))
        {
            return;
        }
    }
    *to = 0;
}

/* ---- the keys: by place, as the PC's scan codes. + 256: with E0 before them ---- */
#define E0 256
static const unsigned short pc_keys[128] =
{
    [0x00] = 0x1e, [0x01] = 0x1f, [0x02] = 0x20, [0x03] = 0x21,     /* A S D F */
    [0x04] = 0x23, [0x05] = 0x22, [0x06] = 0x2c, [0x07] = 0x2d,     /* H G Z X */
    [0x08] = 0x2e, [0x09] = 0x2f, [0x0a] = 0x29, [0x0b] = 0x30,     /* C V, left of 1, B */
    [0x0c] = 0x10, [0x0d] = 0x11, [0x0e] = 0x12, [0x0f] = 0x13,     /* Q W E R */
    [0x10] = 0x15, [0x11] = 0x14, [0x12] = 0x02, [0x13] = 0x03,     /* Y T 1 2 */
    [0x14] = 0x04, [0x15] = 0x05, [0x16] = 0x07, [0x17] = 0x06,     /* 3 4 6 5 */
    [0x18] = 0x0d, [0x19] = 0x0a, [0x1a] = 0x08, [0x1b] = 0x0c,     /* = 9 7 - */
    [0x1c] = 0x09, [0x1d] = 0x0b, [0x1e] = 0x1b, [0x1f] = 0x18,     /* 8 0 ] O */
    [0x20] = 0x16, [0x21] = 0x1a, [0x22] = 0x17, [0x23] = 0x19,     /* U [ I P */
    [0x24] = 0x1c, [0x25] = 0x26, [0x26] = 0x24, [0x27] = 0x28,     /* Return L J ' */
    [0x28] = 0x25, [0x29] = 0x27, [0x2a] = 0x2b, [0x2b] = 0x33,     /* K ; \ , */
    [0x2c] = 0x35, [0x2d] = 0x31, [0x2e] = 0x32, [0x2f] = 0x34,     /* / N M . */
    [0x30] = 0x0f, [0x31] = 0x39, [0x32] = 0x29, [0x33] = 0x0e,     /* Tab Space ` Backspace */
    [0x35] = 0x01,                                                  /* Escape */
    [0x41] = 0x53, [0x43] = 0x37, [0x45] = 0x4e, [0x47] = 0x45,     /* keypad . * +, Clear: Num Lock */
    [0x4b] = 0x35 + E0, [0x4c] = 0x1c + E0, [0x4e] = 0x4a, [0x51] = 0x0d,       /* keypad / Enter - = */
    [0x52] = 0x52, [0x53] = 0x4f, [0x54] = 0x50, [0x55] = 0x51,     /* keypad 0 1 2 3 */
    [0x56] = 0x4b, [0x57] = 0x4c, [0x58] = 0x4d, [0x59] = 0x47,     /* keypad 4 5 6 7 */
    [0x5b] = 0x48, [0x5c] = 0x49,                                   /* keypad 8 9 */
    [0x7a] = 0x3b, [0x78] = 0x3c, [0x63] = 0x3d, [0x76] = 0x3e,     /* F1 F2 F3 F4 */
    [0x60] = 0x3f, [0x61] = 0x40, [0x62] = 0x41, [0x64] = 0x42,     /* F5 F6 F7 F8 */
    [0x65] = 0x43, [0x6d] = 0x44, [0x67] = 0x57, [0x6f] = 0x58,     /* F9 F10 F11 F12 */
    [0x72] = 0x52 + E0, [0x73] = 0x47 + E0, [0x74] = 0x49 + E0,     /* Insert Home Page Up */
    [0x75] = 0x53 + E0, [0x77] = 0x4f + E0, [0x79] = 0x51 + E0,     /* Delete End Page Down */
    [0x7b] = 0x4b + E0, [0x7c] = 0x4d + E0, [0x7d] = 0x50 + E0, [0x7e] = 0x48 + E0,     /* arrows */
};
static const struct
{
    unsigned short mac, pc;
    unsigned mask;              /* in the event's flags, for each side */
}
shifts[] =
{
    { 0x38, 0x2a, 0x2 }, { 0x3c, 0x36, 0x4 }, { 0x3b, 0x1d, 0x1 }, { 0x3e, 0x1d + E0, 0x2000 }, { 0x3a, 0x38, 0x20 }, { 0x3d, 0x38 + E0, 0x40 }
};
#define SHIFTS ((int)(sizeof shifts / sizeof shifts[0]))

/* ---- the picture ---- */
@interface PCView : NSView
{
    uint32_t *pixels;
    int w, h, buttons;
    BOOL held[512];
    CGColorSpaceRef space;
    NSCursor *none;
    NSTrackingArea *area;
}
- (void)look;
- (void)letGo;
- (void)sizeWindow:(double)times;
@property (readonly) NSSize picture;
@end

@implementation PCView
- (instancetype)initWithFrame:(NSRect)r
{
    self = [super initWithFrame:r];
    if (self)
    {
        NSImage *empty = [[NSImage alloc] initWithSize:NSMakeSize(16, 16)];
        pixels = calloc(PCRUN_MOST, 4);
        space = CGColorSpaceCreateDeviceRGB();
        none = [[NSCursor alloc] initWithImage:empty hotSpot:NSZeroPoint];
        self.wantsLayer = YES;
        self.layerContentsRedrawPolicy = NSViewLayerContentsRedrawNever;
        self.layer.backgroundColor = CGColorGetConstantColor(kCGColorBlack);
        self.layer.contentsGravity = kCAGravityResizeAspect;
        self.layer.magnificationFilter = kCAFilterNearest;
    }
    return self;
}
- (NSSize)picture
{
    return NSMakeSize(w, h);
}
- (BOOL)isFlipped
{
    return YES;
}
- (BOOL)acceptsFirstResponder
{
    return YES;
}
- (BOOL)acceptsFirstMouse:(NSEvent *)e
{
    (void)e;
    return YES;
}
/* 60 times a second */
- (void)look
{
    int was = w, wash = h;
    CGDataProviderRef from;
    CGImageRef i;
    CFDataRef data;
    if (!pcrun_picture(pixels, &w, &h, 0) || w < 1)
    {
        return;
    }
    data = CFDataCreate(NULL, (const UInt8 *)pixels, (CFIndex)w * h * 4);
    from = CGDataProviderCreateWithCFData(data);
    i = CGImageCreate((size_t)w, (size_t)h, 8, 32, (size_t)w * 4, space, (CGBitmapInfo)kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little, from, NULL, false,
        kCGRenderingIntentDefault);
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    self.layer.contents = (__bridge id)i;
    [CATransaction commit];
    CGImageRelease(i);
    CGDataProviderRelease(from);
    CFRelease(data);
    if ((w != was || h != wash) && self.window && !(self.window.styleMask & NSWindowStyleMaskFullScreen))
    {
        [self sizeWindow:0];
    }
}
/* the window as large as the picture, or times that; 0: twice for the small ones */
- (void)sizeWindow:(double)times
{
    NSSize s = NSMakeSize(w ? w : 640, h ? h : 400), room = self.window.screen ? self.window.screen.visibleFrame.size : NSMakeSize(1280, 800);
    NSPoint top = NSMakePoint(NSMinX(self.window.frame), NSMaxY(self.window.frame));
    if (times == 0)
    {
        times = s.width <= 400 ? 2 : 1;
    }
    s.width *= times;
    s.height *= times;
    if (s.width > room.width || s.height > room.height - 30)
    {
        double k = MIN(room.width / s.width, (room.height - 30) / s.height);
        s.width = floor(s.width * k);
        s.height = floor(s.height * k);
    }
    self.window.contentAspectRatio = s;
    [self.window setContentSize:s];
    [self.window setFrameTopLeftPoint:top];
}

/* ---- keys ---- */
/* keyboards outside America have one more key, between the left Shift and Z */
static int pc_key_of(int mac)
{
    if (mac == 0x32 && KBGetLayoutType(LMGetKbdType()) == kKeyboardISO)
    {
        return 0x56;
    }
    return mac < 128 ? pc_keys[mac] : 0;
}
- (void)key:(int)k up:(BOOL)up
{
    if (k)
    {
        held[k & 511] = !up;
        pcrun_key(k, up);
    }
}
- (void)keyDown:(NSEvent *)e
{
    if (!(e.modifierFlags & NSEventModifierFlagCommand))
    {
        [self key:pc_key_of(e.keyCode) up:NO];
    }
}
- (void)keyUp:(NSEvent *)e
{
    if (held[pc_key_of(e.keyCode)])
    {
        [self key:pc_key_of(e.keyCode) up:YES];
    }
}
- (void)flagsChanged:(NSEvent *)e
{
    int i;
    for (i = 0; i < SHIFTS; i++)
    {
        BOOL down = (e.modifierFlags & shifts[i].mask) != 0;
        if (down != held[shifts[i].pc])
        {
            [self key:shifts[i].pc up:!down];
        }
    }
    if (e.keyCode == 0x39)                      /* Caps Lock: the Mac tells only that it has changed */
    {
        pcrun_key(0x3a, 0);
        pcrun_key(0x3a, 1);
    }
}
- (void)letGo                                   /* the window is in the background: no key stays down */
{
    int i;
    for (i = 1; i < 512; i++)
    {
        if (held[i])
        {
            [self key:i up:YES];
        }
    }
}

/* ---- the mouse: the PC's pointer is where the Mac's is ---- */
- (void)updateTrackingAreas
{
    [super updateTrackingAreas];
    if (area)
    {
        [self removeTrackingArea:area];
    }
    area = [[NSTrackingArea alloc] initWithRect:self.bounds options:NSTrackingMouseMoved | NSTrackingActiveInKeyWindow | NSTrackingInVisibleRect | NSTrackingCursorUpdate
        owner:self userInfo:nil];
    [self addTrackingArea:area];
}
- (void)resetCursorRects
{
    [self addCursorRect:self.bounds cursor:none];
}
- (void)cursorUpdate:(NSEvent *)e
{
    (void)e;
    [none set];
}
- (void)point:(NSEvent *)e
{
    NSPoint p = [self convertPoint:e.locationInWindow fromView:nil];
    NSSize s = self.bounds.size;
    double k, x, y;
    if (!w || !h || s.width < 1 || s.height < 1)
    {
        return;
    }
    k = MIN(s.width / w, s.height / h);
    x = (p.x - (s.width - w * k) / 2) / k;
    y = (p.y - (s.height - h * k) / 2) / k;
    x = x < 0 ? 0 : x > w - 1 ? w - 1 : x;
    y = y < 0 ? 0 : y > h - 1 ? h - 1 : y;
    pcrun_point((int)x, (int)y, buttons);
}
- (void)mouseMoved:(NSEvent *)e { [self point:e]; }
- (void)mouseDragged:(NSEvent *)e { [self point:e]; }
- (void)rightMouseDragged:(NSEvent *)e { [self point:e]; }
- (void)mouseDown:(NSEvent *)e { buttons |= 1; [self point:e]; }
- (void)mouseUp:(NSEvent *)e { buttons &= ~1; [self point:e]; }
- (void)rightMouseDown:(NSEvent *)e { buttons |= 2; [self point:e]; }
- (void)rightMouseUp:(NSEvent *)e { buttons &= ~2; [self point:e]; }
@end

/* ---- the speaker ---- */
#define RATE 44100
#define PIECE 882
static void more(void *none, AudioQueueRef q, AudioQueueBufferRef b)
{
    (void)none;
    pcrun_sound(b->mAudioData, PIECE, RATE);
    b->mAudioDataByteSize = PIECE * 4;
    AudioQueueEnqueueBuffer(q, b, 0, NULL);
}
static void speaker(void)
{
    AudioStreamBasicDescription d = { 0 };
    AudioQueueRef q = NULL;
    int i;
    d.mSampleRate = RATE;
    d.mFormatID = kAudioFormatLinearPCM;
    d.mFormatFlags = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked;
    d.mBytesPerPacket = d.mBytesPerFrame = 4;
    d.mFramesPerPacket = 1;
    d.mChannelsPerFrame = 2;
    d.mBitsPerChannel = 16;
    if (AudioQueueNewOutput(&d, more, NULL, NULL, NULL, 0, &q))
    {
        return;
    }
    for (i = 0; i < 3; i++)
    {
        AudioQueueBufferRef b;
        if (!AudioQueueAllocateBuffer(q, PIECE * 4, &b))
        {
            more(NULL, q, b);
        }
    }
    AudioQueueStart(q, NULL);
}

/* ---- the program ---- */
@interface Doze : NSObject <NSApplicationDelegate, NSWindowDelegate, NSMenuItemValidation>
@property NSWindow *window;
@property PCView *view;
@property id awake;
@end
@implementation Doze
- (void)say:(NSString *)what more:(NSString *)detail
{
    NSAlert *a = [NSAlert new];
    a.messageText = what;
    a.informativeText = detail;
    [a runModal];
}
- (BOOL)chooseImage
{
    NSOpenPanel *p = [NSOpenPanel openPanel];
    p.message = @"The hard disk of the PC: an image file, for example WHITEIN.IMG";
    p.canChooseDirectories = NO;
    if ([p runModal] != NSModalResponseOK)
    {
        return NO;
    }
    strlcpy(image, p.URL.fileSystemRepresentation, sizeof image);
    save_settings();
    return YES;
}
/* what only a new start can change */
- (void)again
{
    NSTask *t = [NSTask new];
    save_settings();
    pcrun_end();
    t.executableURL = NSBundle.mainBundle.executableURL;
    [t launchAndReturnError:NULL];
    exit(0);
}
- (void)applicationDidFinishLaunching:(NSNotification *)n
{
    (void)n;
    pcrun_card(card);
    while (!there(image) || !pcrun_start(image, folder))
    {
        if (![self chooseImage])
        {
            pcrun_end();
            exit(0);
        }
    }
    save_settings();
    self.window = [[NSWindow alloc] initWithContentRect:NSMakeRect(200, 200, 800, 600)
        styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable backing:NSBackingStoreBuffered defer:NO];
    self.window.releasedWhenClosed = NO;
    self.window.title = @"Doze";
    self.window.delegate = self;
    self.window.collectionBehavior = NSWindowCollectionBehaviorFullScreenPrimary;
    self.view = [[PCView alloc] initWithFrame:NSMakeRect(0, 0, 800, 600)];
    self.window.contentView = self.view;
    [self.window center];
    [self.window makeFirstResponder:self.view];
    [self.window makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];
    /* or the Mac slows it down when the window is behind others */
    self.awake = [NSProcessInfo.processInfo beginActivityWithOptions:NSActivityUserInitiatedAllowingIdleSystemSleep | NSActivityLatencyCritical reason:@"The PC runs"];
    speaker();
    {
        __unsafe_unretained Doze *me = self;
        NSTimer *t = [NSTimer timerWithTimeInterval:1.0 / 60 repeats:YES block:^(NSTimer *x) { (void)x; [me.view look]; }];
        NSTimer *s = [NSTimer timerWithTimeInterval:1 repeats:YES block:^(NSTimer *x) { (void)x; [me name]; }];
        [NSRunLoop.mainRunLoop addTimer:t forMode:NSRunLoopCommonModes];
        [NSRunLoop.mainRunLoop addTimer:s forMode:NSRunLoopCommonModes];
    }
}
- (void)name
{
    double m = pcrun_mips();
    if (pcrun_off())
    {
        self.window.title = @"Doze - the PC is switched off. PC > Restart starts it again";
        return;
    }
    self.window.title = [NSString stringWithFormat:@"Doze - %.0f x %.0f, %d processor%s, %.*f MIPS", self.view.picture.width, self.view.picture.height, pcrun_cores(),
        pcrun_cores() == 1 ? "" : "s", m < 10 ? 1 : 0, m];
}
- (void)windowDidResignKey:(NSNotification *)n
{
    (void)n;
    [self.view letGo];
}
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)a
{
    (void)a;
    return YES;
}
- (void)applicationWillTerminate:(NSNotification *)n
{
    (void)n;
    pcrun_end();
}

/* ---- menus ---- */
- (void)image:(id)s
{
    (void)s;
    if ([self chooseImage])
    {
        [self again];
    }
}
- (void)folder:(id)s
{
    NSOpenPanel *p = [NSOpenPanel openPanel];
    (void)s;
    p.message = @"This folder is the PC's drive D:. Names of 8 letters and an ending of 3 can be seen there";
    p.canChooseDirectories = YES;
    p.canChooseFiles = NO;
    p.canCreateDirectories = YES;
    if ([p runModal] == NSModalResponseOK)
    {
        strlcpy(folder, p.URL.fileSystemRepresentation, sizeof folder);
        [self again];
    }
}
- (void)usb:(id)s
{
    NSSavePanel *p = [NSSavePanel savePanel];
    (void)s;
    p.nameFieldStringValue = @"SpriNTtoDOS-USB.img";
    p.message = @"The PC's hard disk as it is now, for a USB key. Close what is open in the PC first";
    if ([p runModal] != NSModalResponseOK)
    {
        return;
    }
    NSURL *to = p.URL;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        int good = pcrun_copy(to.fileSystemRepresentation);
        dispatch_async(dispatch_get_main_queue(), ^{
            if (good)
            {
                [self say:@"The image is ready" more:@"Write it to a USB key with balenaEtcher, for example. Everything that was on the key is lost then. "
                    "The PC has to start from it in the old way: Legacy boot, or CSM, in its BIOS."];
            }
            else
            {
                [self say:@"The image could not be written" more:@"Is there room for it?"];
            }
        });
    });
}
- (void)restart:(id)s
{
    (void)s;
    pcrun_restart();
}
- (void)three:(id)s                             /* Control-Alt-Delete */
{
    static const int k[3] = { 0x1d, 0x38, 0x53 + E0 };
    int i;
    (void)s;
    for (i = 0; i < 3; i++)
    {
        pcrun_key(k[i], 0);
    }
    for (i = 2; i >= 0; i--)
    {
        pcrun_key(k[i], 1);
    }
}
- (void)cores:(NSMenuItem *)m
{
    processors = (int)m.tag;
    [self again];
}
- (void)card:(NSMenuItem *)m
{
    card = (int)m.tag;
    [self again];
}
- (void)memory:(NSMenuItem *)m
{
    memory = (int)m.tag;
    [self again];
}
- (void)size:(NSMenuItem *)m
{
    [self.view sizeWindow:m.tag / 2.0];
}
- (BOOL)validateMenuItem:(NSMenuItem *)m
{
    if (m.action == @selector(cores:))
    {
        m.state = m.tag == processors ? NSControlStateValueOn : NSControlStateValueOff;
    }
    if (m.action == @selector(card:))
    {
        m.state = m.tag == card ? NSControlStateValueOn : NSControlStateValueOff;
    }
    if (m.action == @selector(memory:))
    {
        m.state = m.tag == memory ? NSControlStateValueOn : NSControlStateValueOff;
    }
    return YES;
}
@end

static NSMenu *menu(NSMenu *bar, NSString *title)
{
    NSMenuItem *i = [NSMenuItem new];
    NSMenu *m = [[NSMenu alloc] initWithTitle:title];
    i.submenu = m;
    [bar addItem:i];
    return m;
}
static NSMenuItem *item(NSMenu *m, NSString *title, SEL what, NSString *key, NSInteger tag)
{
    NSMenuItem *i = [m addItemWithTitle:title action:what keyEquivalent:key];
    i.tag = tag;
    return i;
}
static void menus(void)
{
    NSMenu *bar = [NSMenu new], *m;
    int i;
    m = menu(bar, @"Doze");
    item(m, @"About Doze", @selector(orderFrontStandardAboutPanel:), @"", 0);
    [m addItem:NSMenuItem.separatorItem];
    item(m, @"Hide Doze", @selector(hide:), @"h", 0);
    [m addItem:NSMenuItem.separatorItem];
    item(m, @"Quit Doze", @selector(terminate:), @"q", 0);
    m = menu(bar, @"File");
    item(m, @"Hard Disk C…", @selector(image:), @"o", 0);
    item(m, @"Folder for Drive D…", @selector(folder:), @"", 0);
    [m addItem:NSMenuItem.separatorItem];
    item(m, @"Write Image for a USB Key…", @selector(usb:), @"", 0);
    m = menu(bar, @"PC");
    item(m, @"Restart", @selector(restart:), @"r", 0);
    item(m, @"Control-Alt-Delete", @selector(three:), @"", 0);
    [m addItem:NSMenuItem.separatorItem];
    for (i = 1; i <= 4; i++)
    {
        item(m, [NSString stringWithFormat:i == 1 ? @"%d Processor" : @"%d Processors", i], @selector(cores:), @"", i);
    }
    [m addItem:NSMenuItem.separatorItem];
    for (i = 16; i <= 512; i *= 2)
    {
        item(m, [NSString stringWithFormat:@"%d MB of Memory", i], @selector(memory:), @"", i);
    }
    [m addItem:NSMenuItem.separatorItem];
    item(m, @"Sound Blaster 16", @selector(card:), @"", 0);
    item(m, @"AC'97 Sound", @selector(card:), @"", 1);
    item(m, @"HD Audio", @selector(card:), @"", 2);
    m = menu(bar, @"View");
    item(m, @"Actual Size", @selector(size:), @"1", 2);
    item(m, @"One and a Half", @selector(size:), @"", 3);
    item(m, @"Twice", @selector(size:), @"2", 4);
    item(m, @"Full Screen", @selector(toggleFullScreen:), @"f", 0);
    m = menu(bar, @"Window");
    item(m, @"Minimise", @selector(performMiniaturize:), @"m", 0);
    NSApp.mainMenu = bar;
}

int main(int argc, char **argv)
{
    static Doze *doze;
    load_settings();
    if (argc > 1 && argv[1][0] != '-')
    {
        strlcpy(image, argv[1], sizeof image);
        folder[0] = 0;
        if (argc > 2)
        {
            strlcpy(folder, argv[2], sizeof folder);
        }
    }
    if (!there(image))
    {
        beside(argv[0], "WHITEIN.IMG", image);
        beside(argv[0], "DRIVE_D", folder);
    }
    if (!pcrun_make(memory, processors))        /* first of all: see pcrun.h */
    {
        fprintf(stderr, "Doze: there is not enough memory\n");
        return 1;
    }
    @autoreleasepool
    {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        menus();
        doze = [Doze new];
        NSApp.delegate = doze;
        [NSApp run];
    }
    return 0;
}

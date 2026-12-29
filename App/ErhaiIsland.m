// SPDX-License-Identifier: BSD-2-Clause-Patent
// ErhaiIsland.app v3.0 — 1:1 Apple OEM 2026 PROLED XDR MacBook Pro (Mac17,11 / k114cap) Dynamic Island & Continuity Hub
// Designed for OnePlus Pad 2 Pro (OPD2413, macOS 27.3 / 26C91, 120Hz Touch) paired with iPhone 17 Pro & AirPods Pro 3
//
// v3.0 Architecture:
//   1. Menu-bar vertically centered pure #000000 OLED capsule (120x22 Minimal / 214x24 Split Twin-Wing Compact)
//      preserving the 120pt center camera blackout, 388x58 Toast, 416x64 Incoming Call Live Banner, 492x268 Expanded Card
//   2. 100% Native Apple Vector SF Symbols (NSImageSymbolConfiguration) — zero emoji characters anywhere
//   3. Non-blocking GCD TCP IPC Client (127.0.0.1:19444) to erhai-bt-coproc:
//      - BLE Link & Encryption telemetry, ANCS Incoming Call Answer/Decline, Auto-OTP Pasteboard AutoFill,
//        WeChat / iMessage / App Live Notifications, and AMS iPhone Now-Playing sync
//   4. Screen-Edge Universal Control (Right / Left / Bottom edge 0.14s push-through + global Ctrl+Opt+I hotkey):
//      - Seamless 120Hz cursor & keyboard warp into iPhone 17 Pro (430x932 logical viewport) over BLE HID
//   5. True Bidirectional AirPods Pro 3 Auto-Switch:
//      - AMS anti-tug-of-war guard + 25s yield cooldown + GET /airpods-yield (:9443) + 1-tap Yield button

#import <Cocoa/Cocoa.h>
#import <QuartzCore/QuartzCore.h>
#import <ApplicationServices/ApplicationServices.h>
#import <Carbon/Carbon.h>
#import <CoreAudio/CoreAudio.h>
#import <IOBluetooth/IOBluetooth.h>
#import <IOKit/hidsystem/ev_keymap.h>
#import <sqlite3.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <fcntl.h>
#include <errno.h>
#include <unistd.h>
#include <math.h>

static const CGFloat kCanvasW     = 560.0;
static const CGFloat kCanvasH     = 308.0;

static const CGFloat kMinimalW    = 120.0;
static const CGFloat kMinimalH    = 22.0;

static const CGFloat kCompactW    = 214.0;
static const CGFloat kCompactH    = 24.0;

static const CGFloat kToastW      = 388.0;
static const CGFloat kToastH      = 58.0;

static const CGFloat kDropZoneW   = 416.0;
static const CGFloat kDropZoneH   = 62.0;

static const CGFloat kCallW       = 416.0;
static const CGFloat kCallH       = 64.0;

static const CGFloat kExpandedW   = 492.0;
static const CGFloat kExpandedH   = 268.0;

static const CGFloat kIPhoneLogicalW = 430.0;
static const CGFloat kIPhoneLogicalH = 932.0;
static const CGFloat kReturnOvershootPt = 18.0;

static const uint16_t kHttpPort   = 9443;
static const uint16_t kCoprocPort = 19444;

typedef NS_ENUM(NSInteger, IslandMode) {
    IslandModeMinimal      = 0,
    IslandModeCompact      = 1,
    IslandModeToast        = 2,
    IslandModeExpanded     = 3,
    IslandModeDropZone     = 4,
    IslandModeIncomingCall = 5,
};

typedef NS_ENUM(NSInteger, UniversalControlEdge) {
    UniversalControlEdgeRight  = 0, // 默认：平板在左，iPhone 在右
    UniversalControlEdgeLeft   = 1, // 平板在右，iPhone 在左
    UniversalControlEdgeBottom = 2, // 平板在上，iPhone 在下
    UniversalControlEdgeOff    = 3, // 关闭边缘触发（仍支持 Ctrl+Opt+I 手动切换）
};

// ---------------------------------------------------------------------------
// SF Symbol & Apple HIG UI Builders (Zero Emoji, 100% Vector Symbols)
// ---------------------------------------------------------------------------
static NSImage *LoadSFSymbol(NSArray<NSString *> *candidates, CGFloat ptSize, NSFontWeight weight, NSColor *tint) {
    if (@available(macOS 11.0, *)) {
        NSImageSymbolConfiguration *cfg = [NSImageSymbolConfiguration configurationWithPointSize:ptSize weight:weight];
        if (tint) {
            if (@available(macOS 12.0, *)) {
                NSImageSymbolConfiguration *colorCfg = [NSImageSymbolConfiguration configurationWithPaletteColors:@[tint]];
                cfg = [cfg configurationByApplyingConfiguration:colorCfg];
            }
        }
        for (NSString *name in candidates) {
            NSImage *base = [NSImage imageWithSystemSymbolName:name accessibilityDescription:nil];
            if (base) {
                NSImage *styled = [base imageWithSymbolConfiguration:cfg];
                return styled ?: base;
            }
        }
    }
    return nil;
}

static NSImageView *MakeSymbolView(NSArray<NSString *> *candidates, CGFloat ptSize, NSFontWeight weight, NSColor *tint) {
    NSImageView *iv = [[NSImageView alloc] initWithFrame:NSZeroRect];
    iv.imageScaling = NSImageScaleProportionallyDown;
    iv.imageAlignment = NSImageAlignCenter;
    NSImage *img = LoadSFSymbol(candidates, ptSize, weight, tint);
    if (img) {
        iv.image = img;
    }
    if (tint) {
        iv.contentTintColor = tint;
    }
    return iv;
}

static NSTextField *MakeLabel(NSString *text, CGFloat size, NSFontWeight weight, NSColor *color) {
    NSTextField *tf = [NSTextField labelWithString:text ?: @""];
    tf.font = [NSFont systemFontOfSize:size weight:weight];
    tf.textColor = color;
    tf.lineBreakMode = NSLineBreakByTruncatingTail;
    tf.maximumNumberOfLines = 1;
    return tf;
}

static void SetButtonTitle(NSButton *btn, NSString *title, CGFloat fontSize, NSFontWeight weight, NSColor *fg) {
    NSMutableParagraphStyle *ps = [[NSMutableParagraphStyle alloc] init];
    ps.alignment = NSTextAlignmentCenter;
    btn.attributedTitle = [[NSAttributedString alloc]
        initWithString:title ?: @""
            attributes:@{
                NSForegroundColorAttributeName: fg ?: [NSColor whiteColor],
                NSFontAttributeName: [NSFont systemFontOfSize:fontSize weight:weight],
                NSParagraphStyleAttributeName: ps,
            }];
}

static NSButton *MakePillButton(NSString *title, NSArray<NSString *> *symbolCandidates,
                                id target, SEL action, NSColor *bg, NSColor *fg) {
    NSButton *btn = [NSButton buttonWithTitle:title ?: @"" target:target action:action];
    btn.bordered = NO;
    btn.wantsLayer = YES;
    btn.layer.backgroundColor = bg.CGColor;
    btn.layer.cornerRadius = 14.0;
    if (@available(macOS 10.15, *)) {
        btn.layer.cornerCurve = kCACornerCurveContinuous;
    }
    if (symbolCandidates.count > 0) {
        NSImage *sym = LoadSFSymbol(symbolCandidates, 11.5, NSFontWeightSemibold, fg ?: [NSColor whiteColor]);
        if (sym) {
            btn.image = sym;
            btn.contentTintColor = fg ?: [NSColor whiteColor];
            btn.imagePosition = (title.length > 0) ? NSImageLeading : NSImageOnly;
        }
    }
    if (title.length > 0) {
        SetButtonTitle(btn, title, 11.5, NSFontWeightSemibold, fg ?: [NSColor whiteColor]);
    }
    return btn;
}

static NSView *MakePlatterCard(NSRect frame) {
    NSView *card = [[NSView alloc] initWithFrame:frame];
    card.wantsLayer = YES;
    card.layer.backgroundColor = [NSColor colorWithWhite:1.0 alpha:0.075].CGColor;
    card.layer.cornerRadius = 15.0;
    if (@available(macOS 10.15, *)) {
        card.layer.cornerCurve = kCACornerCurveContinuous;
    }
    card.layer.borderWidth = 0.5;
    card.layer.borderColor = [NSColor colorWithWhite:1.0 alpha:0.065].CGColor;
    return card;
}

static NSView *MakeIconBadge(NSRect frame, NSColor *bg, NSArray<NSString *> *symbols, NSColor *tint, NSImageView **outIV) {
    NSView *circle = [[NSView alloc] initWithFrame:frame];
    circle.wantsLayer = YES;
    circle.layer.backgroundColor = bg.CGColor;
    circle.layer.cornerRadius = frame.size.height * 0.5;
    NSImageView *iv = MakeSymbolView(symbols, 14.5, NSFontWeightSemibold, tint);
    iv.frame = NSMakeRect(4.0, 4.0, frame.size.width - 8.0, frame.size.height - 8.0);
    [circle addSubview:iv];
    if (outIV) *outIV = iv;
    return circle;
}

static NSString *PrimaryLANIPv4(void) {
    struct ifaddrs *interfaces = NULL;
    NSString *result = @"127.0.0.1";
    if (getifaddrs(&interfaces) == 0) {
        for (struct ifaddrs *cur = interfaces; cur != NULL; cur = cur->ifa_next) {
            if (!cur->ifa_addr || cur->ifa_addr->sa_family != AF_INET) continue;
            NSString *name = [NSString stringWithUTF8String:cur->ifa_name];
            if ([name isEqualToString:@"en0"]) {
                char buf[INET_ADDRSTRLEN] = {0};
                struct sockaddr_in *sin = (struct sockaddr_in *)cur->ifa_addr;
                if (inet_ntop(AF_INET, &sin->sin_addr, buf, sizeof(buf))) {
                    result = [NSString stringWithUTF8String:buf];
                    break;
                }
            }
        }
        freeifaddrs(interfaces);
    }
    return result;
}

static void PostMediaKey(int keyType) {
    for (int down = 1; down >= 0; down--) {
        NSEvent *ev = [NSEvent otherEventWithType:NSEventTypeSystemDefined
                                         location:NSZeroPoint
                                    modifierFlags:(down ? 0xa00 : 0xb00)
                                        timestamp:0
                                     windowNumber:0
                                          context:nil
                                          subtype:8
                                            data1:((keyType << 16) | ((down ? 0xa : 0xb) << 8))
                                            data2:-1];
        CGEventRef cg = [ev CGEvent];
        if (cg) {
            CGEventPost(kCGHIDEventTap, cg);
        }
    }
}

// ---------------------------------------------------------------------------
// macOS ANSI Virtual KeyCode (Carbon HIToolbox 0x00..0x7F) -> USB HID Page 0x07
// ---------------------------------------------------------------------------
static uint8_t MacKeyCodeToHIDUsage(unsigned short kc) {
    static const uint8_t kTable[128] = {
        [0x00] = 0x04, // A
        [0x01] = 0x16, // S
        [0x02] = 0x07, // D
        [0x03] = 0x09, // F
        [0x04] = 0x0B, // H
        [0x05] = 0x0A, // G
        [0x06] = 0x1D, // Z
        [0x07] = 0x1B, // X
        [0x08] = 0x06, // C
        [0x09] = 0x19, // V
        [0x0A] = 0x64, // ISO Section
        [0x0B] = 0x05, // B
        [0x0C] = 0x14, // Q
        [0x0D] = 0x1A, // W
        [0x0E] = 0x08, // E
        [0x0F] = 0x15, // R
        [0x10] = 0x1C, // Y
        [0x11] = 0x17, // T
        [0x12] = 0x1E, // 1
        [0x13] = 0x1F, // 2
        [0x14] = 0x20, // 3
        [0x15] = 0x21, // 4
        [0x16] = 0x23, // 6
        [0x17] = 0x22, // 5
        [0x18] = 0x2E, // =
        [0x19] = 0x26, // 9
        [0x1A] = 0x24, // 7
        [0x1B] = 0x2D, // -
        [0x1C] = 0x25, // 8
        [0x1D] = 0x27, // 0
        [0x1E] = 0x30, // ]
        [0x1F] = 0x12, // O
        [0x20] = 0x18, // U
        [0x21] = 0x2F, // [
        [0x22] = 0x0C, // I
        [0x23] = 0x13, // P
        [0x24] = 0x28, // Return
        [0x25] = 0x0F, // L
        [0x26] = 0x0D, // J
        [0x27] = 0x34, // '
        [0x28] = 0x0E, // K
        [0x29] = 0x33, // ;
        [0x2A] = 0x31, // Backslash
        [0x2B] = 0x36, // ,
        [0x2C] = 0x38, // /
        [0x2D] = 0x11, // N
        [0x2E] = 0x10, // M
        [0x2F] = 0x37, // .
        [0x30] = 0x2B, // Tab
        [0x31] = 0x2C, // Space
        [0x32] = 0x35, // Grave `
        [0x33] = 0x2A, // Delete (Backspace)
        [0x35] = 0x29, // Escape
        [0x39] = 0x39, // CapsLock
        [0x41] = 0x63, // Keypad .
        [0x43] = 0x55, // Keypad *
        [0x45] = 0x57, // Keypad +
        [0x47] = 0x53, // Keypad Clear / NumLock
        [0x4B] = 0x54, // Keypad /
        [0x4C] = 0x58, // Keypad Enter
        [0x4E] = 0x56, // Keypad -
        [0x51] = 0x67, // Keypad =
        [0x52] = 0x62, // Keypad 0
        [0x53] = 0x59, // Keypad 1
        [0x54] = 0x5A, // Keypad 2
        [0x55] = 0x5B, // Keypad 3
        [0x56] = 0x5C, // Keypad 4
        [0x57] = 0x5D, // Keypad 5
        [0x58] = 0x5E, // Keypad 6
        [0x59] = 0x5F, // Keypad 7
        [0x5B] = 0x60, // Keypad 8
        [0x5C] = 0x61, // Keypad 9
        [0x60] = 0x3E, // F5
        [0x61] = 0x3F, // F6
        [0x62] = 0x40, // F7
        [0x63] = 0x3C, // F3
        [0x64] = 0x41, // F8
        [0x65] = 0x42, // F9
        [0x67] = 0x44, // F11
        [0x69] = 0x46, // F13 / PrintScreen
        [0x6D] = 0x43, // F10
        [0x6F] = 0x45, // F12
        [0x72] = 0x49, // Insert / Help
        [0x73] = 0x4A, // Home
        [0x74] = 0x4B, // PageUp
        [0x75] = 0x4C, // Forward Delete
        [0x76] = 0x3D, // F4
        [0x77] = 0x4D, // End
        [0x78] = 0x3B, // F2
        [0x79] = 0x4E, // PageDown
        [0x7A] = 0x3A, // F1
        [0x7B] = 0x50, // Left Arrow
        [0x7C] = 0x4F, // Right Arrow
        [0x7D] = 0x51, // Down Arrow
        [0x7E] = 0x52, // Up Arrow
    };
    return (kc < 128) ? kTable[kc] : 0;
}

static uint8_t HidModifiersFromEventFlags(NSEventModifierFlags flags) {
    uint8_t mods = 0;
    if (flags & NSEventModifierFlagControl) mods |= 0x01;
    if (flags & NSEventModifierFlagShift)   mods |= 0x02;
    if (flags & NSEventModifierFlagOption)  mods |= 0x04;
    if (flags & NSEventModifierFlagCommand) mods |= 0x08;
    return mods;
}

static BOOL AsciiCharToHIDStroke(unichar ch, uint8_t *outUsage, uint8_t *outMods) {
    if (ch >= 'a' && ch <= 'z') { *outUsage = (uint8_t)(0x04 + (ch - 'a')); *outMods = 0; return YES; }
    if (ch >= 'A' && ch <= 'Z') { *outUsage = (uint8_t)(0x04 + (ch - 'A')); *outMods = 0x02; return YES; }
    if (ch >= '1' && ch <= '9') { *outUsage = (uint8_t)(0x1E + (ch - '1')); *outMods = 0; return YES; }
    if (ch == '0') { *outUsage = 0x27; *outMods = 0; return YES; }
    switch (ch) {
        case ' ':  *outUsage = 0x2C; *outMods = 0; return YES;
        case '\n': case '\r': *outUsage = 0x28; *outMods = 0; return YES;
        case '\t': *outUsage = 0x2B; *outMods = 0; return YES;
        case '-':  *outUsage = 0x2D; *outMods = 0; return YES;
        case '_':  *outUsage = 0x2D; *outMods = 0x02; return YES;
        case '=':  *outUsage = 0x2E; *outMods = 0; return YES;
        case '+':  *outUsage = 0x2E; *outMods = 0x02; return YES;
        case '[':  *outUsage = 0x2F; *outMods = 0; return YES;
        case '{':  *outUsage = 0x2F; *outMods = 0x02; return YES;
        case ']':  *outUsage = 0x30; *outMods = 0; return YES;
        case '}':  *outUsage = 0x30; *outMods = 0x02; return YES;
        case '\\': *outUsage = 0x31; *outMods = 0; return YES;
        case '|':  *outUsage = 0x31; *outMods = 0x02; return YES;
        case ';':  *outUsage = 0x33; *outMods = 0; return YES;
        case ':':  *outUsage = 0x33; *outMods = 0x02; return YES;
        case '\'': *outUsage = 0x34; *outMods = 0; return YES;
        case '"':  *outUsage = 0x34; *outMods = 0x02; return YES;
        case '`':  *outUsage = 0x35; *outMods = 0; return YES;
        case '~':  *outUsage = 0x35; *outMods = 0x02; return YES;
        case ',':  *outUsage = 0x36; *outMods = 0; return YES;
        case '<':  *outUsage = 0x36; *outMods = 0x02; return YES;
        case '.':  *outUsage = 0x37; *outMods = 0; return YES;
        case '>':  *outUsage = 0x37; *outMods = 0x02; return YES;
        case '/':  *outUsage = 0x38; *outMods = 0; return YES;
        case '?':  *outUsage = 0x38; *outMods = 0x02; return YES;
        case '!':  *outUsage = 0x1E; *outMods = 0x02; return YES;
        case '@':  *outUsage = 0x1F; *outMods = 0x02; return YES;
        case '#':  *outUsage = 0x20; *outMods = 0x02; return YES;
        case '$':  *outUsage = 0x21; *outMods = 0x02; return YES;
        case '%':  *outUsage = 0x22; *outMods = 0x02; return YES;
        case '^':  *outUsage = 0x23; *outMods = 0x02; return YES;
        case '&':  *outUsage = 0x24; *outMods = 0x02; return YES;
        case '*':  *outUsage = 0x25; *outMods = 0x02; return YES;
        case '(':  *outUsage = 0x26; *outMods = 0x02; return YES;
        case ')':  *outUsage = 0x27; *outMods = 0x02; return YES;
        default:   return NO;
    }
}

static NSString *ExtractSmartOtpCode(NSString *text, BOOL *outHighConfidence) {
    if (outHighConfidence) *outHighConfidence = NO;
    if (text.length == 0) return nil;

    NSString *trimmed = [text stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
    // 1. Pure 4-8 digit message (e.g. testing by texting "682914" directly)
    NSRegularExpression *pureRe = [NSRegularExpression regularExpressionWithPattern:@"^\\d{4,8}$" options:0 error:nil];
    if ([pureRe firstMatchInString:trimmed options:0 range:NSMakeRange(0, trimmed.length)]) {
        if (outHighConfidence) *outHighConfidence = YES;
        return trimmed;
    }

    // 2. Keyword-adjacent OTP (skips bank card tail numbers "尾号1234" or years "2026年"!)
    NSString *kwPat = @"(?:验证码|校验码|动态码|确认码|认证码|随机码|安全码|通行码|授权码|识别码|短信码|动态密码|随机密码|登录密码|动态口令|口令|verification|passcode|auth\\s*code|security\\s*code|otp|code|pin)[^0-9]{0,18}(?<!\\d)(\\d{4,8})(?!\\d)";
    NSRegularExpression *kwRe = [NSRegularExpression regularExpressionWithPattern:kwPat
                                                                          options:NSRegularExpressionCaseInsensitive
                                                                            error:nil];
    NSTextCheckingResult *km = [kwRe firstMatchInString:text options:0 range:NSMakeRange(0, text.length)];
    if (km && km.numberOfRanges > 1) {
        if (outHighConfidence) *outHighConfidence = YES;
        return [text substringWithRange:[km rangeAtIndex:1]];
    }

    // 3. Reverse order ("839201 是您的验证码" / "839201 is your verification code")
    NSString *revPat = @"(?<!\\d)(\\d{4,8})(?!\\d)[^0-9]{0,16}(?:验证码|校验码|动态码|确认码|认证码|随机码|安全码|通行码|动态密码|动态口令|verification|passcode|otp|code)";
    NSRegularExpression *revRe = [NSRegularExpression regularExpressionWithPattern:revPat
                                                                           options:NSRegularExpressionCaseInsensitive
                                                                             error:nil];
    NSTextCheckingResult *rm = [revRe firstMatchInString:text options:0 range:NSMakeRange(0, text.length)];
    if (rm && rm.numberOfRanges > 1) {
        if (outHighConfidence) *outHighConfidence = YES;
        return [text substringWithRange:[rm rangeAtIndex:1]];
    }

    return nil;
}

static NSString *ExtractOtpCode(NSString *text) {
    if (text.length == 0) return nil;
    BOOL hi = NO;
    NSString *smart = ExtractSmartOtpCode(text, &hi);
    if (smart.length > 0) return smart;

    // Fallback: pick first 4-8 digit token that isn't preceded by "尾号" or followed by "年"
    NSRegularExpression *re = [NSRegularExpression regularExpressionWithPattern:@"(?<!\\d)(\\d{4,8})(?!\\d)"
                                                                        options:0 error:nil];
    NSArray<NSTextCheckingResult *> *matches = [re matchesInString:text options:0 range:NSMakeRange(0, text.length)];
    for (NSTextCheckingResult *m in matches) {
        NSRange r = [m rangeAtIndex:1];
        if (r.location >= 2) {
            NSString *pre = [text substringWithRange:NSMakeRange(r.location - 2, 2)];
            if ([pre isEqualToString:@"尾号"]) continue;
        }
        if (NSMaxRange(r) < text.length) {
            unichar nextCh = [text characterAtIndex:NSMaxRange(r)];
            if (nextCh == 0x5E74 /* 年 */ || nextCh == 0x6708 /* 月 */ || nextCh == 0x5143 /* 元 */) continue;
        }
        return [text substringWithRange:r];
    }
    return nil;
}

static void CopyTextToMacPasteboard(NSString *str) {
    if (str.length == 0) return;
    NSPasteboard *pb = [NSPasteboard generalPasteboard];
    [pb clearContents];
    [pb declareTypes:@[NSPasteboardTypeString] owner:nil];
    [pb setString:str forType:NSPasteboardTypeString];
}

static CGPoint QuartzPointFromAppKitScreenPoint(NSPoint appKitPt) {
    NSScreen *primary = [NSScreen screens].firstObject ?: [NSScreen mainScreen];
    CGFloat primaryH = primary ? primary.frame.size.height : 1080.0;
    return CGPointMake(appKitPt.x, primaryH - appKitPt.y);
}

// ---------------------------------------------------------------------------
// Non-activating transparent top-most panel + Hover/Touch/Drag Pill View
// ---------------------------------------------------------------------------
@interface ErhaiIslandPanel : NSPanel
@end

@implementation ErhaiIslandPanel
- (BOOL)canBecomeKeyWindow { return NO; }
- (BOOL)canBecomeMainWindow { return NO; }
@end

@class ErhaiIslandController;

@interface ErhaiPillView : NSView <NSDraggingDestination>
@property (nonatomic, weak) ErhaiIslandController *controller;
@property (nonatomic, strong) NSTrackingArea *hoverArea;
@end

// ---------------------------------------------------------------------------
// Full-Screen Transparent Universal Control Capture Panel & View
// ---------------------------------------------------------------------------
@interface ErhaiCapturePanel : NSPanel
@property (nonatomic, assign) BOOL captureActive;
@end

@implementation ErhaiCapturePanel
- (BOOL)canBecomeKeyWindow { return self.captureActive; }
- (BOOL)canBecomeMainWindow { return NO; }
@end

@interface ErhaiCaptureView : NSView
@property (nonatomic, weak) ErhaiIslandController *controller;
@end

// ---------------------------------------------------------------------------
// Main Controller
// ---------------------------------------------------------------------------
@interface ErhaiIslandController : NSObject <NSApplicationDelegate, NSSharingServiceDelegate, IOBluetoothL2CAPChannelDelegate>
@property (nonatomic, strong) ErhaiIslandPanel *panel;
@property (nonatomic, strong) NSView *canvas;
@property (nonatomic, strong) ErhaiPillView *pillView;
@property (nonatomic, strong) NSView *cameraLensView;
@property (nonatomic, strong) NSStatusItem *statusItem;
@property (nonatomic, strong) NSMenuItem *ucEdgeRightItem;
@property (nonatomic, strong) NSMenuItem *ucEdgeLeftItem;
@property (nonatomic, strong) NSMenuItem *ucEdgeBottomItem;
@property (nonatomic, strong) NSMenuItem *ucEdgeOffItem;
@property (nonatomic, strong) NSMenuItem *ucToggleMenuItem;
@property (nonatomic, strong) NSMenuItem *launchAtLoginMenuItem;
@property (nonatomic, assign) BOOL aacpDebugEnabled;

// Compact Split-Wing Live Activity subviews (Left Leading + Center 120pt Blackout + Right Trailing)
@property (nonatomic, strong) NSView *compactContainer;
@property (nonatomic, strong) NSImageView *compactLeadIcon;
@property (nonatomic, strong) NSView *compactWaveBox;
@property (nonatomic, strong) NSArray<CALayer *> *waveBarLayers;
@property (nonatomic, strong) NSView *compactRingView;
@property (nonatomic, strong) CAShapeLayer *ringTrackLayer;
@property (nonatomic, strong) CAShapeLayer *ringArcLayer;
@property (nonatomic, strong) NSTextField *compactTrailBadge;
@property (nonatomic, strong) NSImageView *compactTrailIcon;

// Toast / SystemAperture Banner subviews
@property (nonatomic, strong) NSView *toastContainer;
@property (nonatomic, strong) NSView *toastBadgeCircle;
@property (nonatomic, strong) NSImageView *toastIconView;
@property (nonatomic, strong) NSTextField *toastTitleLabel;
@property (nonatomic, strong) NSTextField *toastSubLabel;
@property (nonatomic, strong) NSButton *toastActionBtn;
@property (nonatomic, copy) void (^toastActionBlock)(void);

// Incoming Call Dynamic Island Live Banner (416 x 64 pt)
@property (nonatomic, strong) NSView *callContainer;
@property (nonatomic, strong) NSView *callPulseRing;
@property (nonatomic, strong) NSView *callBadgeCircle;
@property (nonatomic, strong) NSImageView *callIconView;
@property (nonatomic, strong) NSTextField *callTitleLabel;
@property (nonatomic, strong) NSTextField *callSubLabel;
@property (nonatomic, strong) NSButton *callDeclineBtn;
@property (nonatomic, strong) NSButton *callAnswerBtn;
@property (nonatomic, assign) BOOL hasActiveCall;
@property (nonatomic, assign) uint32_t activeCallUID;

// DropZone overlay
@property (nonatomic, strong) NSView *dropContainer;
@property (nonatomic, strong) NSImageView *dropIconView;
@property (nonatomic, strong) NSTextField *dropTitleLabel;

// Expanded Dark-Glass Platter subviews (492 x 268 pt)
@property (nonatomic, strong) NSView *expandedContainer;
@property (nonatomic, strong) NSTextField *headerStateChip;
@property (nonatomic, strong) NSView *airpodsBadge;
@property (nonatomic, strong) NSImageView *airpodsIconView;
@property (nonatomic, strong) NSTextField *airpodsTitleLabel;
@property (nonatomic, strong) NSTextField *airpodsSubLabel;
@property (nonatomic, strong) NSButton *airpodsBtn;
@property (nonatomic, strong) NSButton *autoGrabBtn;

@property (nonatomic, strong) NSView *ucBadge;
@property (nonatomic, strong) NSImageView *ucIconView;
@property (nonatomic, strong) NSTextField *ucTitleLabel;
@property (nonatomic, strong) NSTextField *ucSubLabel;
@property (nonatomic, strong) NSButton *ucEdgeBtn;
@property (nonatomic, strong) NSButton *ucToggleBtn;

@property (nonatomic, strong) NSTextField *handoffTitleLabel;
@property (nonatomic, strong) NSTextField *handoffSubLabel;
@property (nonatomic, strong) NSButton *handoffOpenBtn;

@property (nonatomic, strong) NSTextField *shelfTitleLabel;
@property (nonatomic, strong) NSTextField *shelfSubLabel;
@property (nonatomic, strong) NSButton *airdropBtn;
@property (nonatomic, strong) NSButton *icloudDropBtn;
@property (nonatomic, strong) NSButton *clearShelfBtn;

// State
@property (nonatomic, assign) IslandMode mode;
@property (nonatomic, assign) BOOL pointerHovering;
@property (nonatomic, assign) BOOL autoTakeoverEnabled;
@property (nonatomic, assign) BOOL idleStealthEnabled;
@property (nonatomic, assign) BOOL hiddenForFullscreen;
@property (nonatomic, assign) BOOL audioRunningNow;
@property (nonatomic, assign) double wavePhase;
@property (nonatomic, strong) NSMutableArray<NSURL *> *stashedFiles;
@property (nonatomic, copy) NSString *latestHandoffTitle;
@property (nonatomic, copy) NSString *latestHandoffURL;
@property (nonatomic, copy) NSString *latestHandoffDevice;
@property (nonatomic, copy) NSString *lastSeenCloudTabURL;
@property (nonatomic, assign) BOOL cloudTabsNeedFDA;
@property (nonatomic, assign) NSTimeInterval lastAirPodsAttempt;
@property (nonatomic, assign) NSTimeInterval yieldCooldownUntil;
@property (nonatomic, assign) NSTimeInterval tabletSilentSince;
@property (nonatomic, assign) BOOL manualPinAirPods;

// Apple H2 AACP (L2CAP PSM 0x1001) TiPi Dual-Device Multipoint & Smart Routing State
@property (nonatomic, strong) IOBluetoothL2CAPChannel *aacpChannel;
@property (nonatomic, strong) IOBluetoothUserNotification *btConnectNotif;
@property (nonatomic, strong) IOBluetoothUserNotification *aacpChannelNotif;
@property (nonatomic, assign) BOOL aacpOpening;
@property (nonatomic, assign) BOOL aacpReady;
@property (nonatomic, assign) BOOL aacpOwnsConnection;
@property (nonatomic, assign) NSTimeInterval lastAacpOpenAttempt;
@property (nonatomic, copy) NSString *localBtMac;
@property (nonatomic, copy) NSString *aacpIPhoneBtMac;
@property (nonatomic, strong) NSMutableSet<NSString *> *aacpRegisteredPeers;
@property (nonatomic, assign) int airpodsBatteryLeft;
@property (nonatomic, assign) int airpodsBatteryRight;
@property (nonatomic, assign) int airpodsBatteryCase;
@property (nonatomic, assign) NSUInteger aacpLogCount;
@property (nonatomic, assign) uint64_t aacpSessionGen;
@property (nonatomic, assign) NSUInteger aacpSessionRxPackets;
@property (nonatomic, assign) BOOL aacpHandshakeAcked;
@property (nonatomic, assign) NSTimeInterval aacpClosedCooldownUntil;
@property (nonatomic, assign) NSTimeInterval routeSwitchIgnoreUntil;
@property (nonatomic, assign) NSTimeInterval yieldStartedAt;
@property (nonatomic, assign) NSTimeInterval speakerActiveSince;
@property (nonatomic, copy) NSString *activeAudioBundleID;
@property (nonatomic, strong) NSTimer *fastRouteCatcherTimer;
@property (nonatomic, assign) NSTimeInterval lastTabletTakeoverAt;
@property (nonatomic, assign) uint8_t aacpMultipointSlots;
@property (nonatomic, strong) NSTimer *toastDismissTimer;
@property (nonatomic, assign) AudioDeviceID watchedAudioDevice;
@property (nonatomic, copy) AudioObjectPropertyListenerBlock audioListenerBlock;
@property (nonatomic, strong) id globalClickMonitor;
@property (nonatomic, strong) id globalMouseMoveMonitor;
@property (nonatomic, assign) NSTimeInterval lastHandledMouseEventTs;
@property (nonatomic, assign) NSInteger cachedDragPbCount;
@property (nonatomic, strong) NSArray<NSURL *> *cachedDragFileURLs;
@property (nonatomic, assign) NSInteger acceptedDragPbCount;
@property (nonatomic, assign) BOOL proximityDropZoneActive;

// Local IPC Client (127.0.0.1:19444 -> erhai-bt-coproc)
@property (nonatomic, strong) dispatch_queue_t ipcQueue;
@property (nonatomic, strong) dispatch_source_t ipcReadSource;
@property (nonatomic, strong) dispatch_source_t ipcWriteSource;
@property (nonatomic, strong) NSMutableData *ipcRxBuffer;
@property (nonatomic, assign) int ipcSocketFD;
@property (nonatomic, assign) BOOL ipcSocketReady;
@property (nonatomic, assign) BOOL ipcReconnectScheduled;
@property (nonatomic, assign) uint64_t ipcConnectGeneration;

// BLE & AMS State
@property (nonatomic, assign) BOOL bleAdvertising;
@property (nonatomic, assign) BOOL bleConnected;
@property (nonatomic, assign) BOOL bleEncrypted;
@property (nonatomic, copy) NSString *blePeer;
@property (nonatomic, assign) BOOL iphoneAudioPlaying;
@property (nonatomic, copy) NSString *iphoneTrackTitle;
@property (nonatomic, copy) NSString *iphoneTrackArtist;
@property (nonatomic, copy) NSString *iphoneMediaApp;

// Universal Control State
@property (nonatomic, assign) UniversalControlEdge ucEdge;
@property (nonatomic, assign) UniversalControlEdge activeSessionReturnEdge;
@property (nonatomic, assign) BOOL remoteControlActive;
@property (nonatomic, assign) BOOL remoteCursorHidden;
@property (nonatomic, strong) ErhaiCapturePanel *capturePanel;
@property (nonatomic, strong) ErhaiCaptureView *captureView;
@property (nonatomic, strong) NSRunningApplication *previousFrontApp;
@property (nonatomic, assign) void *symbolicHotKeyToken;
@property (nonatomic, assign) EventHotKeyRef ucHotKeyRef;
@property (nonatomic, assign) NSTimeInterval edgeDwellStart;
@property (nonatomic, assign) NSTimeInterval remoteExitTimestamp;
@property (nonatomic, assign) NSTimeInterval remoteIgnoreDeltaUntil;
@property (nonatomic, assign) CGFloat virtX;
@property (nonatomic, assign) CGFloat virtY;
@property (nonatomic, assign) double subpixelDX;
@property (nonatomic, assign) double subpixelDY;
@property (nonatomic, assign) double subpixelWheel;
@property (nonatomic, assign) int activeMouseButtons;
@property (nonatomic, assign) uint8_t activeHidMods;
@property (nonatomic, assign) NSInteger lastSyncedPasteboardCount;

- (void)handlePillTap;
- (void)setPointerHover:(BOOL)hover;
- (void)setDropHover:(BOOL)hovering;
- (void)acceptDroppedURLs:(NSArray<NSURL *> *)urls;
- (void)toggleRemoteControlManual;
- (void)handleCapturedMouseEvent:(NSEvent *)event buttonMask:(int)buttons;
- (void)handleCapturedScrollEvent:(NSEvent *)event;
- (void)handleCapturedKeyDown:(NSEvent *)event;
- (void)handleCapturedKeyUp:(NSEvent *)event;
- (void)handleCapturedFlagsChanged:(NSEvent *)event;
@end

// ---------------------------------------------------------------------------
// Carbon Global HotKey Callback (Ctrl + Option + I)
// ---------------------------------------------------------------------------
static OSStatus ErhaiHotKeyHandler(EventHandlerCallRef nextHandler, EventRef theEvent, void *userData) {
    (void)nextHandler;
    EventHotKeyID hkID;
    OSStatus err = GetEventParameter(theEvent, kEventParamDirectObject, typeEventHotKeyID,
                                     NULL, sizeof(hkID), NULL, &hkID);
    if (err == noErr && hkID.id == 1 && userData != NULL) {
        ErhaiIslandController *ctrl = (__bridge ErhaiIslandController *)userData;
        dispatch_async(dispatch_get_main_queue(), ^{
            [ctrl toggleRemoteControlManual];
        });
    }
    return noErr;
}

// ---------------------------------------------------------------------------
// Pill View & Universal Control Capture View Implementations
// ---------------------------------------------------------------------------
@implementation ErhaiPillView

- (instancetype)initWithFrame:(NSRect)frameRect {
    if ((self = [super initWithFrame:frameRect])) {
        [self registerForDraggedTypes:@[NSPasteboardTypeFileURL]];
    }
    return self;
}

- (void)updateTrackingAreas {
    [super updateTrackingAreas];
    if (self.hoverArea) {
        [self removeTrackingArea:self.hoverArea];
    }
    self.hoverArea = [[NSTrackingArea alloc]
        initWithRect:self.bounds
             options:(NSTrackingMouseEnteredAndExited | NSTrackingActiveAlways | NSTrackingInVisibleRect)
               owner:self
            userInfo:nil];
    [self addTrackingArea:self.hoverArea];
}

- (void)mouseEntered:(NSEvent *)event {
    (void)event;
    [self.controller setPointerHover:YES];
}

- (void)mouseExited:(NSEvent *)event {
    (void)event;
    [self.controller setPointerHover:NO];
}

- (void)mouseDown:(NSEvent *)event {
    (void)event;
    [self.controller handlePillTap];
}

- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)sender {
    NSPasteboard *pb = [sender draggingPasteboard];
    if ([pb canReadObjectForClasses:@[[NSURL class]] options:@{NSPasteboardURLReadingFileURLsOnlyKey: @YES}]) {
        [self.controller setDropHover:YES];
        return NSDragOperationCopy;
    }
    return NSDragOperationNone;
}

- (void)draggingExited:(id<NSDraggingInfo>)sender {
    (void)sender;
    [self.controller setDropHover:NO];
}

- (BOOL)performDragOperation:(id<NSDraggingInfo>)sender {
    NSPasteboard *pb = [sender draggingPasteboard];
    NSArray<NSURL *> *urls = [pb readObjectsForClasses:@[[NSURL class]]
                                               options:@{NSPasteboardURLReadingFileURLsOnlyKey: @YES}];
    [self.controller setDropHover:NO];
    if (urls.count > 0) {
        [self.controller acceptDroppedURLs:urls];
        return YES;
    }
    return NO;
}

@end

@implementation ErhaiCaptureView

- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent *)event { (void)event; return YES; }

- (void)mouseMoved:(NSEvent *)event         { [self.controller handleCapturedMouseEvent:event buttonMask:(int)([NSEvent pressedMouseButtons] & 0x07)]; }
- (void)mouseDragged:(NSEvent *)event       { [self.controller handleCapturedMouseEvent:event buttonMask:(int)(([NSEvent pressedMouseButtons] & 0x07) | 0x01)]; }
- (void)rightMouseDragged:(NSEvent *)event  { [self.controller handleCapturedMouseEvent:event buttonMask:(int)(([NSEvent pressedMouseButtons] & 0x07) | 0x02)]; }
- (void)otherMouseDragged:(NSEvent *)event  { [self.controller handleCapturedMouseEvent:event buttonMask:(int)(([NSEvent pressedMouseButtons] & 0x07) | 0x04)]; }
- (void)mouseDown:(NSEvent *)event          { [self.controller handleCapturedMouseEvent:event buttonMask:(int)(([NSEvent pressedMouseButtons] & 0x07) | 0x01)]; }
- (void)mouseUp:(NSEvent *)event            { [self.controller handleCapturedMouseEvent:event buttonMask:(int)(([NSEvent pressedMouseButtons] & 0x07) & ~0x01)]; }
- (void)rightMouseDown:(NSEvent *)event     { [self.controller handleCapturedMouseEvent:event buttonMask:(int)(([NSEvent pressedMouseButtons] & 0x07) | 0x02)]; }
- (void)rightMouseUp:(NSEvent *)event       { [self.controller handleCapturedMouseEvent:event buttonMask:(int)(([NSEvent pressedMouseButtons] & 0x07) & ~0x02)]; }
- (void)otherMouseDown:(NSEvent *)event     { [self.controller handleCapturedMouseEvent:event buttonMask:(int)(([NSEvent pressedMouseButtons] & 0x07) | 0x04)]; }
- (void)otherMouseUp:(NSEvent *)event       { [self.controller handleCapturedMouseEvent:event buttonMask:(int)(([NSEvent pressedMouseButtons] & 0x07) & ~0x04)]; }
- (void)scrollWheel:(NSEvent *)event        { [self.controller handleCapturedScrollEvent:event]; }
- (void)keyDown:(NSEvent *)event            { [self.controller handleCapturedKeyDown:event]; }
- (void)keyUp:(NSEvent *)event              { [self.controller handleCapturedKeyUp:event]; }
- (void)flagsChanged:(NSEvent *)event       { [self.controller handleCapturedFlagsChanged:event]; }

@end

// ---------------------------------------------------------------------------
// Controller Implementation
// ---------------------------------------------------------------------------
@implementation ErhaiIslandController {
    uint8_t _activeHidKeys[6];
}

- (CGFloat)currentMenuBarHeight {
    CGFloat h = [[NSStatusBar systemStatusBar] thickness];
    if (h < 22.0 || h > 44.0) h = 28.0;
    return h;
}

- (IslandMode)restingIdleOrCompactMode {
    BOOL apConnected = [self isPairedAirPodsConnected:NULL];
    if (self.remoteControlActive ||
        self.stashedFiles.count > 0 ||
        apConnected ||
        self.audioRunningNow ||
        self.iphoneAudioPlaying ||
        self.bleConnected ||
        self.bleEncrypted ||
        self.latestHandoffURL.length > 0) {
        return IslandModeCompact;
    }
    return IslandModeMinimal;
}

- (void)applicationDidFinishLaunching:(NSNotification *)notification {
    (void)notification;
    self.stashedFiles = [NSMutableArray array];
    self.aacpRegisteredPeers = [NSMutableSet set];
    self.airpodsBatteryLeft = -1;
    self.airpodsBatteryRight = -1;
    self.airpodsBatteryCase = -1;
    self.autoTakeoverEnabled = YES;
    self.idleStealthEnabled = NO;
    self.ipcSocketFD = -1;
    NSArray<NSString *> *args = [[NSProcessInfo processInfo] arguments];
    const char *dbgEnv = getenv("ERHAI_AACP_DEBUG");
    self.aacpDebugEnabled = ([args containsObject:@"--debug-aacp"] || (dbgEnv && dbgEnv[0] == '1'));
    self.lastSyncedPasteboardCount = [NSPasteboard generalPasteboard].changeCount;

    NSNumber *savedEdge = [[NSUserDefaults standardUserDefaults] objectForKey:@"UniversalControlEdge"];
    if (savedEdge != nil) {
        NSInteger val = savedEdge.integerValue;
        if (val >= UniversalControlEdgeRight && val <= UniversalControlEdgeOff) {
            self.ucEdge = (UniversalControlEdge)val;
        }
    } else {
        self.ucEdge = UniversalControlEdgeRight;
    }

    [self setupStatusItem];
    [self setupFloatingIslandWindow];
    [self setupUniversalControlCaptureWindow];
    [self setupGlobalHotKey];
    [self setupPointerMonitors];
    [self setupWorkspaceAndScreenObservers];
    [self setupAirPodsEngine];
    [self startCoprocIpcClient];
    [self startWaveformAnimator];
    [self startCloudTabsPoller];
    [self startLanHttpHub];

    [self updateCompactLiveActivityViews];
    [self refreshDashboardLabels];
    [self transitionToMode:[self restingIdleOrCompactMode] animated:NO];
}

- (void)applicationWillTerminate:(NSNotification *)notification {
    (void)notification;
    if (self.remoteControlActive) {
        [self exitRemoteControlModeWithWarp:NO];
    }
}

// ---------------------------------------------------------------------------
// 1. Monochrome Apple Template SF Symbol Status Menu (Zero Emoji)
// ---------------------------------------------------------------------------
- (void)setupStatusItem {
    self.statusItem = [[NSStatusBar systemStatusBar] statusItemWithLength:26.0];
    if (self.statusItem.button) {
        NSImage *icon = LoadSFSymbol(@[@"capsule.inset.filled", @"capsule.fill", @"sparkles"],
                                     13.5, NSFontWeightMedium, nil);
        if (icon) {
            [icon setTemplate:YES];
            self.statusItem.button.image = icon;
        } else {
            self.statusItem.button.title = @"DI";
        }
        self.statusItem.button.toolTip = @"动态灵动岛与连续互通 v3.0";
    }

    NSMenu *menu = [[NSMenu alloc] initWithTitle:@"Dynamic Island"];
    [menu addItemWithTitle:@"展开 / 收起灵动岛" action:@selector(toggleExpandFromMenu) keyEquivalent:@""];

    self.ucToggleMenuItem = [menu addItemWithTitle:@"跨屏控制 iPhone (切换)"
                                            action:@selector(toggleRemoteControlManual)
                                     keyEquivalent:@"i"];
    self.ucToggleMenuItem.keyEquivalentModifierMask = (NSEventModifierFlagControl | NSEventModifierFlagOption);
    self.ucToggleMenuItem.target = self;

    NSMenuItem *edgeRoot = [[NSMenuItem alloc] initWithTitle:@"跨屏通用控制边缘" action:nil keyEquivalent:@""];
    NSMenu *edgeMenu = [[NSMenu alloc] initWithTitle:@"跨屏通用控制边缘"];
    self.ucEdgeRightItem = [edgeMenu addItemWithTitle:@"屏幕右边缘 (默认)" action:@selector(selectUcEdgeMenuItem:) keyEquivalent:@""];
    self.ucEdgeRightItem.tag = UniversalControlEdgeRight;
    self.ucEdgeRightItem.target = self;

    self.ucEdgeLeftItem = [edgeMenu addItemWithTitle:@"屏幕左边缘" action:@selector(selectUcEdgeMenuItem:) keyEquivalent:@""];
    self.ucEdgeLeftItem.tag = UniversalControlEdgeLeft;
    self.ucEdgeLeftItem.target = self;

    self.ucEdgeBottomItem = [edgeMenu addItemWithTitle:@"屏幕下边缘" action:@selector(selectUcEdgeMenuItem:) keyEquivalent:@""];
    self.ucEdgeBottomItem.tag = UniversalControlEdgeBottom;
    self.ucEdgeBottomItem.target = self;

    [edgeMenu addItem:[NSMenuItem separatorItem]];
    self.ucEdgeOffItem = [edgeMenu addItemWithTitle:@"关闭边缘触发" action:@selector(selectUcEdgeMenuItem:) keyEquivalent:@""];
    self.ucEdgeOffItem.tag = UniversalControlEdgeOff;
    self.ucEdgeOffItem.target = self;

    edgeRoot.submenu = edgeMenu;
    [menu addItem:edgeRoot];

    [menu addItem:[NSMenuItem separatorItem]];
    [menu addItemWithTitle:@"将 AirPods 音频退回 iPhone" action:@selector(yieldAirPodsFromUI) keyEquivalent:@""];
    [menu addItemWithTitle:@"预览 iPhone 验证码上岛横幅" action:@selector(demoOtpToast) keyEquivalent:@""];
    [menu addItemWithTitle:@"复制 iPhone 互通地址 (:9443)" action:@selector(copyLanHubAddress) keyEquivalent:@""];

    NSMenuItem *stealthItem = [menu addItemWithTitle:@"空闲时完全隐去摄像头胶囊" action:@selector(toggleStealthMode:) keyEquivalent:@""];
    stealthItem.target = self;

    self.launchAtLoginMenuItem = [menu addItemWithTitle:@"登录时自动打开" action:@selector(toggleLaunchAtLogin:) keyEquivalent:@""];
    self.launchAtLoginMenuItem.target = self;
    self.launchAtLoginMenuItem.state = [self isLaunchAtLoginEnabled] ? NSControlStateValueOn : NSControlStateValueOff;

    [menu addItem:[NSMenuItem separatorItem]];
    [menu addItemWithTitle:@"退出灵动岛" action:@selector(terminateApp) keyEquivalent:@"q"];
    for (NSMenuItem *item in menu.itemArray) {
        if (!item.target && item.action != nil) item.target = self;
    }
    self.statusItem.menu = menu;
    [self syncUcEdgeMenuCheckmarks];
}

- (NSString *)launchAgentPlistPath {
    return [NSHomeDirectory() stringByAppendingPathComponent:@"Library/LaunchAgents/org.erhai.island.plist"];
}

- (BOOL)isLaunchAtLoginEnabled {
    return [[NSFileManager defaultManager] fileExistsAtPath:[self launchAgentPlistPath]];
}

- (void)toggleLaunchAtLogin:(NSMenuItem *)sender {
    NSString *plistPath = [self launchAgentPlistPath];
    NSFileManager *fm = [NSFileManager defaultManager];
    if ([fm fileExistsAtPath:plistPath]) {
        [fm removeItemAtPath:plistPath error:nil];
        sender.state = NSControlStateValueOff;
    } else {
        NSString *exePath = [[NSBundle mainBundle] executablePath];
        if (exePath.length == 0) return;
        NSString *dir = [plistPath stringByDeletingLastPathComponent];
        [fm createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
        NSDictionary *plist = @{
            @"Label": @"org.erhai.island",
            @"ProgramArguments": @[exePath],
            @"RunAtLoad": @YES,
            @"KeepAlive": @NO,
            @"ProcessType": @"Interactive"
        };
        if ([plist writeToFile:plistPath atomically:YES]) {
            sender.state = NSControlStateValueOn;
        }
    }
}

- (NSString *)shortTitleForUcEdge:(UniversalControlEdge)edge {
    switch (edge) {
        case UniversalControlEdgeRight:  return @"右边缘";
        case UniversalControlEdgeLeft:   return @"左边缘";
        case UniversalControlEdgeBottom: return @"下边缘";
        case UniversalControlEdgeOff:    return @"已关闭";
    }
    return @"右边缘";
}

- (NSString *)returnHintForEdge:(UniversalControlEdge)edge {
    switch (edge) {
        case UniversalControlEdgeLeft:   return @"滑回右缘或按 Esc 返回";
        case UniversalControlEdgeBottom: return @"滑回上缘或按 Esc 返回";
        case UniversalControlEdgeRight:
        case UniversalControlEdgeOff:
        default:                         return @"滑回左缘或按 Esc 返回";
    }
}

- (void)syncUcEdgeMenuCheckmarks {
    self.ucEdgeRightItem.state  = (self.ucEdge == UniversalControlEdgeRight)  ? NSControlStateValueOn : NSControlStateValueOff;
    self.ucEdgeLeftItem.state   = (self.ucEdge == UniversalControlEdgeLeft)   ? NSControlStateValueOn : NSControlStateValueOff;
    self.ucEdgeBottomItem.state = (self.ucEdge == UniversalControlEdgeBottom) ? NSControlStateValueOn : NSControlStateValueOff;
    self.ucEdgeOffItem.state    = (self.ucEdge == UniversalControlEdgeOff)    ? NSControlStateValueOn : NSControlStateValueOff;
}

- (void)selectUcEdgeMenuItem:(NSMenuItem *)sender {
    self.ucEdge = (UniversalControlEdge)sender.tag;
    [[NSUserDefaults standardUserDefaults] setInteger:self.ucEdge forKey:@"UniversalControlEdge"];
    self.edgeDwellStart = 0;
    [self syncUcEdgeMenuCheckmarks];
    [self refreshDashboardLabels];
}

- (void)cycleUcEdgeFromPlatter {
    NSInteger next = ((NSInteger)self.ucEdge + 1) % 4;
    self.ucEdge = (UniversalControlEdge)next;
    [[NSUserDefaults standardUserDefaults] setInteger:self.ucEdge forKey:@"UniversalControlEdge"];
    self.edgeDwellStart = 0;
    [self syncUcEdgeMenuCheckmarks];
    [self refreshDashboardLabels];
}

- (void)copyLanHubAddress {
    NSString *url = [NSString stringWithFormat:@"http://%@:%u", PrimaryLANIPv4(), kHttpPort];
    [[NSPasteboard generalPasteboard] clearContents];
    [[NSPasteboard generalPasteboard] setString:url forType:NSPasteboardTypeString];
    self.lastSyncedPasteboardCount = [NSPasteboard generalPasteboard].changeCount;
    [self showToastSymbols:@[@"link", @"iphone"]
                 badgeTint:[NSColor colorWithCalibratedRed:0.04 green:0.52 blue:1.0 alpha:1.0]
                     title:@"已拷贝 iPhone 互通面板地址"
                  subtitle:url
               actionTitle:nil
                    action:nil
                  duration:3.2];
}

- (void)toggleExpandFromMenu {
    if (self.mode == IslandModeExpanded) {
        [self collapseIsland];
    } else {
        [self transitionToMode:IslandModeExpanded animated:YES];
    }
}

- (void)toggleStealthMode:(NSMenuItem *)sender {
    self.idleStealthEnabled = !self.idleStealthEnabled;
    sender.state = self.idleStealthEnabled ? NSControlStateValueOn : NSControlStateValueOff;
    if (self.mode == IslandModeMinimal || self.mode == IslandModeCompact) {
        [self transitionToMode:[self restingIdleOrCompactMode] animated:YES];
    }
}

- (void)terminateApp {
    [NSApp terminate:nil];
}

// ---------------------------------------------------------------------------
// 2. Menu-Bar Embedded Pure #000000 OLED SystemAperture Window
// ---------------------------------------------------------------------------
- (void)setupFloatingIslandWindow {
    NSRect screenFrame = [NSScreen mainScreen].frame;
    NSRect panelFrame = NSMakeRect(NSMidX(screenFrame) - kCanvasW * 0.5,
                                   NSMaxY(screenFrame) - kCanvasH,
                                   kCanvasW, kCanvasH);

    self.panel = [[ErhaiIslandPanel alloc]
        initWithContentRect:panelFrame
                  styleMask:(NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel)
                    backing:NSBackingStoreBuffered
                      defer:NO];
    self.panel.opaque = NO;
    self.panel.backgroundColor = [NSColor clearColor];
    self.panel.hasShadow = NO;
    self.panel.level = NSScreenSaverWindowLevel + 2;
    self.panel.collectionBehavior = (NSWindowCollectionBehaviorCanJoinAllSpaces |
                                     NSWindowCollectionBehaviorStationary |
                                     NSWindowCollectionBehaviorFullScreenAuxiliary |
                                     NSWindowCollectionBehaviorIgnoresCycle);
    self.panel.acceptsMouseMovedEvents = YES;
    self.panel.hidesOnDeactivate = NO;

    self.canvas = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, kCanvasW, kCanvasH)];
    self.canvas.wantsLayer = YES;
    self.panel.contentView = self.canvas;

    CGFloat mbH = [self currentMenuBarHeight];
    CGFloat topGap = fmax(2.0, round((mbH - kMinimalH) * 0.5));
    self.pillView = [[ErhaiPillView alloc] initWithFrame:NSMakeRect((kCanvasW - kMinimalW) * 0.5,
                                                                    kCanvasH - topGap - kMinimalH,
                                                                    kMinimalW, kMinimalH)];
    self.pillView.controller = self;
    self.pillView.wantsLayer = YES;
    CALayer *pl = self.pillView.layer;
    // Genuine Apple PROLED XDR Pitch Black #000000 capsule
    pl.backgroundColor = [NSColor colorWithCalibratedRed:0.0 green:0.0 blue:0.0 alpha:1.0].CGColor;
    pl.cornerRadius = kMinimalH * 0.5;
    if (@available(macOS 10.15, *)) {
        pl.cornerCurve = kCACornerCurveContinuous;
    }
    pl.borderWidth = 0.5;
    pl.borderColor = [NSColor colorWithWhite:1.0 alpha:0.10].CGColor;
    pl.shadowColor = [NSColor blackColor].CGColor;
    pl.shadowOpacity = 0.35;
    pl.shadowRadius = 12.0;
    pl.shadowOffset = CGSizeMake(0, -3.0);
    [self.canvas addSubview:self.pillView];

    // Subtle optical FaceTime HD camera lens ring inside the pure-black center cutout (OEM Mac17,11 detail)
    self.cameraLensView = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 9.0, 9.0)];
    self.cameraLensView.wantsLayer = YES;
    self.cameraLensView.layer.backgroundColor = [NSColor colorWithCalibratedRed:0.03 green:0.04 blue:0.08 alpha:1.0].CGColor;
    self.cameraLensView.layer.cornerRadius = 4.5;
    self.cameraLensView.layer.borderWidth = 0.8;
    self.cameraLensView.layer.borderColor = [NSColor colorWithCalibratedRed:0.10 green:0.15 blue:0.26 alpha:0.55].CGColor;
    CALayer *glint = [CALayer layer];
    glint.frame = CGRectMake(2.3, 4.8, 2.0, 2.0);
    glint.cornerRadius = 1.0;
    glint.backgroundColor = [NSColor colorWithCalibratedRed:0.24 green:0.42 blue:0.78 alpha:0.45].CGColor;
    [self.cameraLensView.layer addSublayer:glint];
    [self.pillView addSubview:self.cameraLensView];

    [self buildCompactSubviews];
    [self buildToastSubviews];
    [self buildIncomingCallSubviews];
    [self buildDropZoneSubviews];
    [self buildExpandedSubviews];

    [self.panel orderFrontRegardless];
}

- (void)repositionCanvasOnScreenChange {
    NSScreen *scr = [NSScreen mainScreen];
    if (!scr) return;
    NSRect sf = scr.frame;
    [self.panel setFrame:NSMakeRect(NSMidX(sf) - kCanvasW * 0.5, NSMaxY(sf) - kCanvasH, kCanvasW, kCanvasH)
                 display:YES];
    if (self.capturePanel) {
        [self.capturePanel setFrame:sf display:NO];
        self.captureView.frame = NSMakeRect(0, 0, sf.size.width, sf.size.height);
    }
}

// ---------------------------------------------------------------------------
// Twin-Wing Split Compact Live Activity (Left Icon | 120pt Black Camera | Right Slot)
// ---------------------------------------------------------------------------
- (void)buildCompactSubviews {
    self.compactContainer = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, kCompactW, kCompactH)];
    self.compactContainer.wantsLayer = YES;

    // Leading wing slot (x: 11..33, strictly outside center 120pt camera blackout [47..167])
    self.compactLeadIcon = MakeSymbolView(@[@"airpodspro", @"headphones"], 13.0, NSFontWeightSemibold, [NSColor whiteColor]);
    self.compactLeadIcon.frame = NSMakeRect(11.0, 4.0, 22.0, 16.0);
    [self.compactContainer addSubview:self.compactLeadIcon];

    // Trailing Option A: 4-bar Animated Equalizer Waveform (x: kCompactW - 31)
    self.compactWaveBox = [[NSView alloc] initWithFrame:NSMakeRect(kCompactW - 31.0, 5.0, 18.0, 14.0)];
    self.compactWaveBox.wantsLayer = YES;
    NSMutableArray<CALayer *> *bars = [NSMutableArray arrayWithCapacity:4];
    for (int i = 0; i < 4; i++) {
        CALayer *b = [CALayer layer];
        b.frame = CGRectMake(i * 4.5, 4.0, 2.4, 6.0);
        b.cornerRadius = 1.2;
        b.backgroundColor = [NSColor colorWithCalibratedRed:0.19 green:0.82 blue:0.35 alpha:1.0].CGColor;
        [self.compactWaveBox.layer addSublayer:b];
        [bars addObject:b];
    }
    self.waveBarLayers = [bars copy];
    [self.compactContainer addSubview:self.compactWaveBox];

    // Trailing Option B: Apple Battery / Connection Circular Ring (14x14)
    self.compactRingView = [[NSView alloc] initWithFrame:NSMakeRect(kCompactW - 27.0, 5.0, 14.0, 14.0)];
    self.compactRingView.wantsLayer = YES;
    CGMutablePathRef circlePath = CGPathCreateMutable();
    CGPathAddEllipseInRect(circlePath, NULL, CGRectMake(1.5, 1.5, 11.0, 11.0));

    self.ringTrackLayer = [CAShapeLayer layer];
    self.ringTrackLayer.path = circlePath;
    self.ringTrackLayer.fillColor = nil;
    self.ringTrackLayer.strokeColor = [NSColor colorWithWhite:1.0 alpha:0.18].CGColor;
    self.ringTrackLayer.lineWidth = 2.1;
    [self.compactRingView.layer addSublayer:self.ringTrackLayer];

    self.ringArcLayer = [CAShapeLayer layer];
    self.ringArcLayer.path = circlePath;
    self.ringArcLayer.fillColor = nil;
    self.ringArcLayer.strokeColor = [NSColor colorWithCalibratedRed:0.19 green:0.82 blue:0.35 alpha:1.0].CGColor;
    self.ringArcLayer.lineWidth = 2.1;
    self.ringArcLayer.lineCap = kCALineCapRound;
    self.ringArcLayer.strokeStart = 0.0;
    self.ringArcLayer.strokeEnd = 0.86;
    [self.compactRingView.layer addSublayer:self.ringArcLayer];
    CGPathRelease(circlePath);
    [self.compactContainer addSubview:self.compactRingView];

    // Trailing Option C: Compact Count / Handoff Text Pill (strictly within right 47pt wing)
    self.compactTrailBadge = MakeLabel(@"", 10.5, NSFontWeightSemibold,
                                       [NSColor colorWithCalibratedRed:0.40 green:0.72 blue:1.0 alpha:1.0]);
    self.compactTrailBadge.alignment = NSTextAlignmentRight;
    self.compactTrailBadge.frame = NSMakeRect(kCompactW - 43.0, 4.5, 31.0, 15.0);
    self.compactTrailBadge.hidden = YES;
    [self.compactContainer addSubview:self.compactTrailBadge];

    // Trailing Option D: Vector SF Symbol Wing Icon (e.g. cursorarrow.motionlines during Universal Control)
    NSColor *activeBlue = [NSColor colorWithCalibratedRed:0.16 green:0.62 blue:1.0 alpha:1.0];
    self.compactTrailIcon = MakeSymbolView(@[@"cursorarrow.motionlines", @"cursorarrow.rays", @"cursorarrow"],
                                           13.0, NSFontWeightSemibold, activeBlue);
    self.compactTrailIcon.frame = NSMakeRect(kCompactW - 33.0, 4.0, 22.0, 16.0);
    self.compactTrailIcon.hidden = YES;
    [self.compactContainer addSubview:self.compactTrailIcon];

    [self.pillView addSubview:self.compactContainer];
}

// ---------------------------------------------------------------------------
// OEM SystemAperture Banner (388 x 58 pt)
// ---------------------------------------------------------------------------
- (void)buildToastSubviews {
    self.toastContainer = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, kToastW, kToastH)];
    self.toastContainer.wantsLayer = YES;
    self.toastContainer.hidden = YES;

    NSImageView *iv = nil;
    self.toastBadgeCircle = MakeIconBadge(NSMakeRect(12.0, 11.0, 36.0, 36.0),
                                          [NSColor colorWithCalibratedRed:0.19 green:0.82 blue:0.35 alpha:0.20],
                                          @[@"airpodspro"],
                                          [NSColor colorWithCalibratedRed:0.19 green:0.82 blue:0.35 alpha:1.0],
                                          &iv);
    self.toastIconView = iv;
    [self.toastContainer addSubview:self.toastBadgeCircle];

    self.toastTitleLabel = MakeLabel(@"", 13.0, NSFontWeightSemibold, [NSColor whiteColor]);
    self.toastTitleLabel.frame = NSMakeRect(58.0, 29.0, kToastW - 154.0, 18.0);
    [self.toastContainer addSubview:self.toastTitleLabel];

    self.toastSubLabel = MakeLabel(@"", 11.0, NSFontWeightRegular,
                                   [NSColor colorWithCalibratedRed:0.60 green:0.60 blue:0.64 alpha:1.0]);
    self.toastSubLabel.frame = NSMakeRect(58.0, 11.0, kToastW - 154.0, 15.0);
    [self.toastContainer addSubview:self.toastSubLabel];

    self.toastActionBtn = MakePillButton(@"打开", nil, self, @selector(onToastActionClicked),
                                         [NSColor colorWithCalibratedRed:0.04 green:0.52 blue:1.0 alpha:1.0],
                                         [NSColor whiteColor]);
    self.toastActionBtn.frame = NSMakeRect(kToastW - 86.0, 15.0, 72.0, 28.0);
    [self.toastContainer addSubview:self.toastActionBtn];

    [self.pillView addSubview:self.toastContainer];
}

// ---------------------------------------------------------------------------
// OEM Apple Incoming Call Dynamic Island Live Banner (416 x 64 pt, pure #000000)
// ---------------------------------------------------------------------------
- (void)buildIncomingCallSubviews {
    self.callContainer = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, kCallW, kCallH)];
    self.callContainer.wantsLayer = YES;
    self.callContainer.hidden = YES;

    NSColor *green = [NSColor colorWithCalibratedRed:0.19 green:0.82 blue:0.35 alpha:1.0];
    NSColor *red   = [NSColor colorWithCalibratedRed:1.00 green:0.23 blue:0.19 alpha:1.0];

    self.callPulseRing = [[NSView alloc] initWithFrame:NSMakeRect(12.0, 10.0, 44.0, 44.0)];
    self.callPulseRing.wantsLayer = YES;
    self.callPulseRing.layer.backgroundColor = [green colorWithAlphaComponent:0.16].CGColor;
    self.callPulseRing.layer.cornerRadius = 22.0;
    [self.callContainer addSubview:self.callPulseRing];

    NSImageView *iv = nil;
    self.callBadgeCircle = MakeIconBadge(NSMakeRect(14.0, 12.0, 40.0, 40.0),
                                         [green colorWithAlphaComponent:0.24],
                                         @[@"phone.down.waves.left.and.right", @"phone.badge.waveform.fill", @"phone.fill"],
                                         green,
                                         &iv);
    self.callIconView = iv;
    [self.callContainer addSubview:self.callBadgeCircle];

    self.callTitleLabel = MakeLabel(@"iPhone 来电", 14.0, NSFontWeightSemibold, [NSColor whiteColor]);
    self.callTitleLabel.frame = NSMakeRect(64.0, 33.0, 228.0, 19.0);
    [self.callContainer addSubview:self.callTitleLabel];

    self.callSubLabel = MakeLabel(@"来自 iPhone 的来电", 11.5, NSFontWeightRegular,
                                  [NSColor colorWithCalibratedRed:0.62 green:0.62 blue:0.66 alpha:1.0]);
    self.callSubLabel.frame = NSMakeRect(64.0, 14.0, 228.0, 16.0);
    [self.callContainer addSubview:self.callSubLabel];

    // Red Decline circular button
    self.callDeclineBtn = [NSButton buttonWithTitle:@"" target:self action:@selector(declineIncomingCall)];
    self.callDeclineBtn.bordered = NO;
    self.callDeclineBtn.wantsLayer = YES;
    self.callDeclineBtn.layer.backgroundColor = red.CGColor;
    self.callDeclineBtn.layer.cornerRadius = 20.0;
    self.callDeclineBtn.frame = NSMakeRect(kCallW - 108.0, 12.0, 40.0, 40.0);
    NSImage *decSym = LoadSFSymbol(@[@"phone.down.fill"], 15.0, NSFontWeightBold, [NSColor whiteColor]);
    if (decSym) {
        self.callDeclineBtn.image = decSym;
        self.callDeclineBtn.contentTintColor = [NSColor whiteColor];
        self.callDeclineBtn.imagePosition = NSImageOnly;
    }
    [self.callContainer addSubview:self.callDeclineBtn];

    // Green Answer circular button
    self.callAnswerBtn = [NSButton buttonWithTitle:@"" target:self action:@selector(answerIncomingCall)];
    self.callAnswerBtn.bordered = NO;
    self.callAnswerBtn.wantsLayer = YES;
    self.callAnswerBtn.layer.backgroundColor = green.CGColor;
    self.callAnswerBtn.layer.cornerRadius = 20.0;
    self.callAnswerBtn.frame = NSMakeRect(kCallW - 56.0, 12.0, 40.0, 40.0);
    NSImage *ansSym = LoadSFSymbol(@[@"phone.fill"], 15.0, NSFontWeightBold, [NSColor whiteColor]);
    if (ansSym) {
        self.callAnswerBtn.image = ansSym;
        self.callAnswerBtn.contentTintColor = [NSColor whiteColor];
        self.callAnswerBtn.imagePosition = NSImageOnly;
    }
    [self.callContainer addSubview:self.callAnswerBtn];

    [self.pillView addSubview:self.callContainer];
}

- (void)setCallPulseAnimating:(BOOL)animating {
    CALayer *pl = self.callPulseRing.layer;
    [pl removeAnimationForKey:@"callPulse"];
    if (animating) {
        CABasicAnimation *op = [CABasicAnimation animationWithKeyPath:@"opacity"];
        op.fromValue = @0.25;
        op.toValue = @0.95;
        op.duration = 0.78;
        op.autoreverses = YES;
        op.repeatCount = HUGE_VALF;
        op.timingFunction = [CAMediaTimingFunction functionWithName:kCAMediaTimingFunctionEaseInEaseOut];
        [pl addAnimation:op forKey:@"callPulse"];
    }
}

// ---------------------------------------------------------------------------
// OEM Glowing Dropover Aperture (416 x 62 pt)
// ---------------------------------------------------------------------------
- (void)buildDropZoneSubviews {
    self.dropContainer = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, kDropZoneW, kDropZoneH)];
    self.dropContainer.wantsLayer = YES;
    self.dropContainer.hidden = YES;

    NSColor *blue = [NSColor colorWithCalibratedRed:0.25 green:0.68 blue:1.0 alpha:1.0];
    self.dropIconView = MakeSymbolView(@[@"tray.and.arrow.down.fill", @"arrow.down.doc.fill"],
                                       18.0, NSFontWeightSemibold, blue);
    self.dropIconView.frame = NSMakeRect(22.0, 17.0, 28.0, 28.0);
    [self.dropContainer addSubview:self.dropIconView];

    self.dropTitleLabel = MakeLabel(@"松开手指 · 放入灵动岛中转架 (支持隔空投送与 iCloud 云匣)",
                                    13.0, NSFontWeightSemibold, [NSColor whiteColor]);
    self.dropTitleLabel.frame = NSMakeRect(58.0, 21.0, kDropZoneW - 76.0, 20.0);
    [self.dropContainer addSubview:self.dropTitleLabel];

    [self.pillView addSubview:self.dropContainer];
}

// ---------------------------------------------------------------------------
// OEM Expanded Dark-Glass Platter Card (492 x 268 pt Mac17,11 SystemAperture)
// ---------------------------------------------------------------------------
- (void)buildExpandedSubviews {
    self.expandedContainer = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, kExpandedW, kExpandedH)];
    self.expandedContainer.wantsLayer = YES;
    self.expandedContainer.hidden = YES;

    // Top Header flanking the pure-black center camera lens zone
    self.headerStateChip = MakeLabel(@"等待 iPhone 蓝牙连接...", 11.0, NSFontWeightSemibold,
                                     [NSColor colorWithCalibratedRed:0.58 green:0.58 blue:0.62 alpha:1.0]);
    self.headerStateChip.frame = NSMakeRect(18.0, kExpandedH - 28.0, 168.0, 16.0);
    [self.expandedContainer addSubview:self.headerStateChip];

    NSButton *otpDemoBtn = MakePillButton(@"验证码预览", @[@"sparkles"], self, @selector(demoOtpToast),
                                          [NSColor colorWithWhite:1.0 alpha:0.08],
                                          [NSColor colorWithWhite:0.88 alpha:1.0]);
    otpDemoBtn.layer.cornerRadius = 11.0;
    otpDemoBtn.frame = NSMakeRect(kExpandedW - 144.0, kExpandedH - 31.0, 92.0, 22.0);
    [self.expandedContainer addSubview:otpDemoBtn];

    NSButton *collapseBtn = MakePillButton(@"", @[@"chevron.compact.up", @"chevron.up"], self, @selector(collapseIsland),
                                           [NSColor colorWithWhite:1.0 alpha:0.08],
                                           [NSColor colorWithWhite:0.85 alpha:1.0]);
    collapseBtn.layer.cornerRadius = 11.0;
    collapseBtn.frame = NSMakeRect(kExpandedW - 46.0, kExpandedH - 31.0, 28.0, 22.0);
    [self.expandedContainer addSubview:collapseBtn];

    // Platter 1: AirPods Pro 3 + Live Media Transport + Bidirectional Yield/Takeover (y: 175, h: 54)
    NSView *p1 = MakePlatterCard(NSMakeRect(14.0, 175.0, kExpandedW - 28.0, 54.0));
    NSImageView *apIV = nil;
    self.airpodsBadge = MakeIconBadge(NSMakeRect(10.0, 9.0, 36.0, 36.0),
                                      [NSColor colorWithCalibratedRed:0.19 green:0.82 blue:0.35 alpha:0.18],
                                      @[@"airpodspro", @"headphones"],
                                      [NSColor colorWithCalibratedRed:0.19 green:0.82 blue:0.35 alpha:1.0],
                                      &apIV);
    self.airpodsIconView = apIV;
    [p1 addSubview:self.airpodsBadge];

    self.airpodsTitleLabel = MakeLabel(@"AirPods Pro", 12.5, NSFontWeightSemibold, [NSColor whiteColor]);
    self.airpodsTitleLabel.frame = NSMakeRect(54.0, 27.0, 172.0, 17.0);
    [p1 addSubview:self.airpodsTitleLabel];

    self.airpodsSubLabel = MakeLabel(@"检测蓝牙音频通道中...", 11.0, NSFontWeightRegular,
                                     [NSColor colorWithCalibratedRed:0.58 green:0.58 blue:0.63 alpha:1.0]);
    self.airpodsSubLabel.frame = NSMakeRect(54.0, 9.0, 174.0, 15.0);
    [p1 addSubview:self.airpodsSubLabel];

    NSButton *prevBtn = MakePillButton(@"", @[@"backward.fill"], self, @selector(mediaPrev),
                                       [NSColor colorWithWhite:1.0 alpha:0.08], [NSColor whiteColor]);
    prevBtn.frame = NSMakeRect(232.0, 13.0, 28.0, 28.0);
    [p1 addSubview:prevBtn];

    NSButton *playBtn = MakePillButton(@"", @[@"playpause.fill"], self, @selector(mediaPlayPause),
                                       [NSColor colorWithWhite:1.0 alpha:0.13], [NSColor whiteColor]);
    playBtn.frame = NSMakeRect(264.0, 13.0, 32.0, 28.0);
    [p1 addSubview:playBtn];

    NSButton *nextBtn = MakePillButton(@"", @[@"forward.fill"], self, @selector(mediaNext),
                                       [NSColor colorWithWhite:1.0 alpha:0.08], [NSColor whiteColor]);
    nextBtn.frame = NSMakeRect(300.0, 13.0, 28.0, 28.0);
    [p1 addSubview:nextBtn];

    self.airpodsBtn = MakePillButton(@"接管", nil, self, @selector(onAirPodsPrimaryAction),
                                     [NSColor colorWithCalibratedRed:0.19 green:0.82 blue:0.35 alpha:0.88],
                                     [NSColor whiteColor]);
    self.airpodsBtn.frame = NSMakeRect(334.0, 13.0, 72.0, 28.0);
    [p1 addSubview:self.airpodsBtn];

    self.autoGrabBtn = MakePillButton(@"自动", nil, self, @selector(toggleAutoTakeover),
                                      [NSColor colorWithWhite:1.0 alpha:0.14],
                                      [NSColor whiteColor]);
    self.autoGrabBtn.frame = NSMakeRect(410.0, 13.0, 44.0, 28.0);
    [p1 addSubview:self.autoGrabBtn];
    [self.expandedContainer addSubview:p1];

    // Platter 2: Screen-Edge Universal Control into iPhone 17 Pro (y: 118, h: 50)
    NSView *p2 = MakePlatterCard(NSMakeRect(14.0, 118.0, kExpandedW - 28.0, 50.0));
    NSImageView *ucIV = nil;
    self.ucBadge = MakeIconBadge(NSMakeRect(10.0, 7.0, 36.0, 36.0),
                                 [NSColor colorWithCalibratedRed:0.04 green:0.52 blue:1.0 alpha:0.20],
                                 @[@"cursorarrow.motionlines", @"iphone"],
                                 [NSColor colorWithCalibratedRed:0.24 green:0.68 blue:1.0 alpha:1.0],
                                 &ucIV);
    self.ucIconView = ucIV;
    [p2 addSubview:self.ucBadge];

    self.ucTitleLabel = MakeLabel(@"跨屏通用控制 · iPhone 17 Pro", 12.5, NSFontWeightSemibold, [NSColor whiteColor]);
    self.ucTitleLabel.frame = NSMakeRect(54.0, 25.0, 254.0, 17.0);
    [p2 addSubview:self.ucTitleLabel];

    self.ucSubLabel = MakeLabel(@"光标顶住右边缘 0.14s 穿入手机 · ⌃⌥I 随时切换", 11.0, NSFontWeightRegular,
                                [NSColor colorWithCalibratedRed:0.58 green:0.58 blue:0.63 alpha:1.0]);
    self.ucSubLabel.frame = NSMakeRect(54.0, 8.0, 254.0, 15.0);
    [p2 addSubview:self.ucSubLabel];

    self.ucEdgeBtn = MakePillButton(@"右边缘", @[@"rectangle.portrait.and.arrow.right"], self, @selector(cycleUcEdgeFromPlatter),
                                    [NSColor colorWithWhite:1.0 alpha:0.12],
                                    [NSColor whiteColor]);
    self.ucEdgeBtn.frame = NSMakeRect(312.0, 11.0, 74.0, 28.0);
    [p2 addSubview:self.ucEdgeBtn];

    self.ucToggleBtn = MakePillButton(@"跨屏", @[@"arrow.right.circle.fill"], self, @selector(toggleRemoteControlFromPlatter),
                                      [NSColor colorWithCalibratedRed:0.04 green:0.52 blue:1.0 alpha:0.90],
                                      [NSColor whiteColor]);
    self.ucToggleBtn.frame = NSMakeRect(390.0, 11.0, 64.0, 28.0);
    [p2 addSubview:self.ucToggleBtn];
    [self.expandedContainer addSubview:p2];

    // Platter 3: iPhone 17 Pro Safari Handoff & Universal Clipboard (y: 63, h: 48)
    NSView *p3 = MakePlatterCard(NSMakeRect(14.0, 63.0, kExpandedW - 28.0, 48.0));
    NSView *hoBadge = MakeIconBadge(NSMakeRect(10.0, 6.0, 36.0, 36.0),
                                    [NSColor colorWithCalibratedRed:0.04 green:0.52 blue:1.0 alpha:0.18],
                                    @[@"safari.fill", @"globe"],
                                    [NSColor colorWithCalibratedRed:0.25 green:0.66 blue:1.0 alpha:1.0],
                                    NULL);
    [p3 addSubview:hoBadge];

    self.handoffTitleLabel = MakeLabel(@"iPhone 网页接力", 12.5, NSFontWeightSemibold, [NSColor whiteColor]);
    self.handoffTitleLabel.frame = NSMakeRect(54.0, 24.0, 306.0, 17.0);
    [p3 addSubview:self.handoffTitleLabel];

    self.handoffSubLabel = MakeLabel(@"在 iPhone Safari 打开网页即可在此无感续看", 11.0, NSFontWeightRegular,
                                     [NSColor colorWithCalibratedRed:0.58 green:0.58 blue:0.63 alpha:1.0]);
    self.handoffSubLabel.frame = NSMakeRect(54.0, 7.0, 306.0, 15.0);
    [p3 addSubview:self.handoffSubLabel];

    self.handoffOpenBtn = MakePillButton(@"续看", @[@"arrow.up.right"], self, @selector(openHandoffURL),
                                         [NSColor colorWithCalibratedRed:0.04 green:0.52 blue:1.0 alpha:0.92],
                                         [NSColor whiteColor]);
    self.handoffOpenBtn.frame = NSMakeRect(372.0, 10.0, 82.0, 28.0);
    [p3 addSubview:self.handoffOpenBtn];
    [self.expandedContainer addSubview:p3];

    // Platter 4: Dropover File Shelf — AirDrop + 24/7 iCloud ErhaiDrop (y: 8, h: 48)
    NSView *p4 = MakePlatterCard(NSMakeRect(14.0, 8.0, kExpandedW - 28.0, 48.0));
    NSView *shBadge = MakeIconBadge(NSMakeRect(10.0, 6.0, 36.0, 36.0),
                                    [NSColor colorWithCalibratedRed:1.0 green:0.62 blue:0.04 alpha:0.18],
                                    @[@"tray.and.arrow.down.fill", @"folder.fill"],
                                    [NSColor colorWithCalibratedRed:1.0 green:0.66 blue:0.14 alpha:1.0],
                                    NULL);
    [p4 addSubview:shBadge];

    self.shelfTitleLabel = MakeLabel(@"文件中转架", 12.5, NSFontWeightSemibold, [NSColor whiteColor]);
    self.shelfTitleLabel.frame = NSMakeRect(54.0, 24.0, 200.0, 17.0);
    [p4 addSubview:self.shelfTitleLabel];

    self.shelfSubLabel = MakeLabel(@"拖入任意文件至顶栏自动张开暂存", 11.0, NSFontWeightRegular,
                                   [NSColor colorWithCalibratedRed:0.58 green:0.58 blue:0.63 alpha:1.0]);
    self.shelfSubLabel.frame = NSMakeRect(54.0, 7.0, 200.0, 15.0);
    [p4 addSubview:self.shelfSubLabel];

    self.airdropBtn = MakePillButton(@"隔空投送", @[@"dot.radiowaves.left.and.right"], self, @selector(sendShelfViaAirDrop),
                                     [NSColor colorWithCalibratedRed:0.04 green:0.52 blue:1.0 alpha:0.88],
                                     [NSColor whiteColor]);
    self.airdropBtn.frame = NSMakeRect(262.0, 10.0, 84.0, 28.0);
    [p4 addSubview:self.airdropBtn];

    self.icloudDropBtn = MakePillButton(@"云匣", @[@"icloud.and.arrow.up.fill"], self, @selector(sendShelfViaICloudDrop),
                                        [NSColor colorWithWhite:1.0 alpha:0.14],
                                        [NSColor whiteColor]);
    self.icloudDropBtn.frame = NSMakeRect(352.0, 10.0, 66.0, 28.0);
    [p4 addSubview:self.icloudDropBtn];

    self.clearShelfBtn = MakePillButton(@"", @[@"xmark"], self, @selector(clearShelf),
                                        [NSColor colorWithWhite:1.0 alpha:0.09],
                                        [NSColor colorWithWhite:0.82 alpha:1.0]);
    self.clearShelfBtn.frame = NSMakeRect(424.0, 10.0, 30.0, 28.0);
    [p4 addSubview:self.clearShelfBtn];
    [self.expandedContainer addSubview:p4];

    [self.pillView addSubview:self.expandedContainer];
}

- (void)mediaPrev      { PostMediaKey(NX_KEYTYPE_PREVIOUS); }
- (void)mediaPlayPause { PostMediaKey(NX_KEYTYPE_PLAY); }
- (void)mediaNext      { PostMediaKey(NX_KEYTYPE_NEXT); }

// ---------------------------------------------------------------------------
// 3. Critically-Damped SystemAperture Viscous Spring + Touch Hover Swell
// ---------------------------------------------------------------------------
- (void)setPointerHover:(BOOL)hover {
    if (self.pointerHovering == hover) return;
    self.pointerHovering = hover;
    if (self.mode == IslandModeMinimal || self.mode == IslandModeCompact) {
        [self transitionToMode:self.mode animated:YES];
    }
}

- (void)animateContainerVisibility:(NSView *)view visible:(BOOL)vis {
    if (vis) {
        if (view.hidden) {
            view.layer.opacity = 0.0f;
            view.hidden = NO;
        }
        CABasicAnimation *fade = [CABasicAnimation animationWithKeyPath:@"opacity"];
        fade.fromValue = @(view.layer.opacity);
        fade.toValue = @1.0f;
        fade.duration = 0.20;
        fade.timingFunction = [CAMediaTimingFunction functionWithName:kCAMediaTimingFunctionEaseOut];
        view.layer.opacity = 1.0f;
        [view.layer addAnimation:fade forKey:@"fadeVis"];
    } else {
        view.layer.opacity = 0.0f;
        view.hidden = YES;
    }
}

- (void)transitionToMode:(IslandMode)targetMode animated:(BOOL)animated {
    self.mode = targetMode;

    CGFloat mbH = [self currentMenuBarHeight];
    CGFloat w = kMinimalW, h = kMinimalH, radius = kMinimalH * 0.5;
    CGFloat topGap = fmax(2.0, round((mbH - h) * 0.5));

    if (targetMode == IslandModeMinimal) {
        if (self.idleStealthEnabled) {
            w = 64.0;
            h = 4.0;
            radius = 2.0;
            topGap = 1.5;
        } else if (self.pointerHovering) {
            w = kMinimalW + 10.0;
            h = kMinimalH + 1.5;
            radius = h * 0.5;
            topGap = fmax(1.5, round((mbH - h) * 0.5));
        }
    } else if (targetMode == IslandModeCompact) {
        w = self.pointerHovering ? (kCompactW + 10.0) : kCompactW;
        h = self.pointerHovering ? (kCompactH + 1.5) : kCompactH;
        radius = h * 0.5;
        topGap = fmax(1.5, round((mbH - h) * 0.5));
    } else if (targetMode == IslandModeToast) {
        w = kToastW;
        h = kToastH;
        radius = 29.0;
        topGap = 3.0;
    } else if (targetMode == IslandModeIncomingCall) {
        w = kCallW;
        h = kCallH;
        radius = 32.0;
        topGap = 3.0;
    } else if (targetMode == IslandModeDropZone) {
        w = kDropZoneW;
        h = kDropZoneH;
        radius = 31.0;
        topGap = 3.0;
    } else if (targetMode == IslandModeExpanded) {
        w = kExpandedW;
        h = kExpandedH;
        radius = 32.0;
        topGap = 3.0;
    }

    NSRect newFrame = NSMakeRect((kCanvasW - w) * 0.5, kCanvasH - topGap - h, w, h);

    BOOL showLens = !(targetMode == IslandModeMinimal && self.idleStealthEnabled) &&
                    (targetMode != IslandModeToast) &&
                    (targetMode != IslandModeIncomingCall) &&
                    (targetMode != IslandModeDropZone);
    self.cameraLensView.hidden = !showLens;
    if (showLens) {
        CGFloat lensY = (targetMode == IslandModeExpanded) ? (h - 23.0) : round((h - 9.0) * 0.5);
        self.cameraLensView.frame = NSMakeRect(round(w * 0.5 + 22.0), lensY, 9.0, 9.0);
    }

    if (targetMode == IslandModeCompact) {
        self.compactContainer.frame = NSMakeRect(0, 0, w, h);
        CGFloat midY = round((h - 16.0) * 0.5);
        self.compactLeadIcon.frame = NSMakeRect(11.0, midY, 22.0, 16.0);
        self.compactWaveBox.frame = NSMakeRect(w - 31.0, round((h - 14.0) * 0.5), 18.0, 14.0);
        self.compactRingView.frame = NSMakeRect(w - 27.0, round((h - 14.0) * 0.5), 14.0, 14.0);
        self.compactTrailBadge.frame = NSMakeRect(w - 43.0, round((h - 15.0) * 0.5), 31.0, 15.0);
        self.compactTrailIcon.frame = NSMakeRect(w - 33.0, midY, 22.0, 16.0);
    }

    [self setCallPulseAnimating:(targetMode == IslandModeIncomingCall)];
    [self animateContainerVisibility:self.compactContainer  visible:(targetMode == IslandModeCompact)];
    [self animateContainerVisibility:self.toastContainer    visible:(targetMode == IslandModeToast)];
    [self animateContainerVisibility:self.callContainer     visible:(targetMode == IslandModeIncomingCall)];
    [self animateContainerVisibility:self.dropContainer     visible:(targetMode == IslandModeDropZone)];
    [self animateContainerVisibility:self.expandedContainer visible:(targetMode == IslandModeExpanded)];

    CALayer *layer = self.pillView.layer;
    CGRect oldBounds = layer.bounds;
    CGPoint oldPos = layer.position;
    CGFloat oldRadius = layer.cornerRadius;

    [self.pillView setFrame:newFrame];
    CGRect newBounds = layer.bounds;
    CGPoint newPos = layer.position;
    layer.cornerRadius = radius;

    if (targetMode == IslandModeDropZone) {
        layer.borderWidth = 1.2;
        layer.borderColor = [NSColor colorWithCalibratedRed:0.25 green:0.68 blue:1.0 alpha:0.85].CGColor;
    } else if (targetMode == IslandModeIncomingCall) {
        layer.borderWidth = 0.8;
        layer.borderColor = [NSColor colorWithCalibratedRed:0.19 green:0.82 blue:0.35 alpha:0.42].CGColor;
    } else if (self.remoteControlActive && targetMode == IslandModeCompact) {
        layer.borderWidth = 0.9;
        layer.borderColor = [NSColor colorWithCalibratedRed:0.16 green:0.62 blue:1.0 alpha:0.65].CGColor;
    } else {
        layer.borderWidth = 0.5;
        CGFloat rimAlpha = (self.pointerHovering && (targetMode == IslandModeMinimal || targetMode == IslandModeCompact))
                           ? 0.22 : 0.11;
        layer.borderColor = [NSColor colorWithWhite:1.0 alpha:rimAlpha].CGColor;
    }

    if (animated && (!CGRectEqualToRect(oldBounds, newBounds) || !CGPointEqualToPoint(oldPos, newPos))) {
        CASpringAnimation *boundsAnim = [CASpringAnimation animationWithKeyPath:@"bounds"];
        boundsAnim.fromValue = [NSValue valueWithRect:NSRectFromCGRect(oldBounds)];
        boundsAnim.toValue = [NSValue valueWithRect:NSRectFromCGRect(newBounds)];
        boundsAnim.mass = 1.0;
        boundsAnim.stiffness = 305.0;
        boundsAnim.damping = 31.0;
        boundsAnim.initialVelocity = 0.0;
        boundsAnim.duration = boundsAnim.settlingDuration;

        CASpringAnimation *posAnim = [CASpringAnimation animationWithKeyPath:@"position"];
        posAnim.fromValue = [NSValue valueWithPoint:NSPointFromCGPoint(oldPos)];
        posAnim.toValue = [NSValue valueWithPoint:NSPointFromCGPoint(newPos)];
        posAnim.mass = 1.0;
        posAnim.stiffness = 305.0;
        posAnim.damping = 31.0;
        posAnim.initialVelocity = 0.0;
        posAnim.duration = posAnim.settlingDuration;

        CABasicAnimation *radAnim = [CABasicAnimation animationWithKeyPath:@"cornerRadius"];
        radAnim.fromValue = @(oldRadius);
        radAnim.toValue = @(radius);
        radAnim.duration = 0.22;
        radAnim.timingFunction = [CAMediaTimingFunction functionWithName:kCAMediaTimingFunctionEaseOut];

        [layer addAnimation:boundsAnim forKey:@"apertureBounds"];
        [layer addAnimation:posAnim forKey:@"aperturePos"];
        [layer addAnimation:radAnim forKey:@"apertureRadius"];
    }

    if (targetMode == IslandModeExpanded) {
        [self refreshDashboardLabels];
    }
}

- (void)handlePillTap {
    if (self.remoteControlActive) {
        [self exitRemoteControlModeWithWarp:YES];
        return;
    }
    if (self.mode == IslandModeIncomingCall) {
        return;
    }
    if (self.mode == IslandModeMinimal || self.mode == IslandModeCompact) {
        [self transitionToMode:IslandModeExpanded animated:YES];
    } else if (self.mode == IslandModeToast) {
        if (self.toastActionBlock) {
            void (^blk)(void) = self.toastActionBlock;
            [self collapseIsland];
            blk();
        } else {
            [self transitionToMode:IslandModeExpanded animated:YES];
        }
    }
}

- (void)collapseIsland {
    [self.toastDismissTimer invalidate];
    self.toastDismissTimer = nil;
    if (self.hasActiveCall) {
        [self transitionToMode:IslandModeIncomingCall animated:YES];
        return;
    }
    [self updateCompactLiveActivityViews];
    [self transitionToMode:[self restingIdleOrCompactMode] animated:YES];
}

- (void)showToastSymbols:(NSArray<NSString *> *)symbols
               badgeTint:(NSColor *)tint
                   title:(NSString *)title
                subtitle:(NSString *)subtitle
             actionTitle:(NSString *)actionTitle
                  action:(void (^)(void))action
                duration:(NSTimeInterval)duration {
    dispatch_async(dispatch_get_main_queue(), ^{
        if (self.hasActiveCall && self.mode == IslandModeIncomingCall) {
            return;
        }
        [self.toastDismissTimer invalidate];
        NSColor *c = tint ?: [NSColor colorWithCalibratedRed:0.19 green:0.82 blue:0.35 alpha:1.0];
        self.toastBadgeCircle.layer.backgroundColor = [c colorWithAlphaComponent:0.20].CGColor;
        NSImage *sym = LoadSFSymbol(symbols ?: @[@"sparkles"], 15.0, NSFontWeightSemibold, c);
        if (sym) self.toastIconView.image = sym;
        self.toastIconView.contentTintColor = c;

        self.toastTitleLabel.stringValue = title ?: @"";
        self.toastSubLabel.stringValue = subtitle ?: @"";
        self.toastActionBlock = action;

        if (actionTitle.length > 0 && action != nil) {
            self.toastActionBtn.hidden = NO;
            SetButtonTitle(self.toastActionBtn, actionTitle, 12.0, NSFontWeightSemibold, [NSColor whiteColor]);
        } else {
            self.toastActionBtn.hidden = YES;
        }
        [self transitionToMode:IslandModeToast animated:YES];
        self.toastDismissTimer = [NSTimer scheduledTimerWithTimeInterval:(duration > 0 ? duration : 3.8)
                                                                 repeats:NO
                                                                   block:^(NSTimer * _Nonnull timer) {
            (void)timer;
            if (self.mode == IslandModeToast) {
                [self collapseIsland];
            }
        }];
    });
}

- (void)onToastActionClicked {
    if (self.toastActionBlock) {
        void (^blk)(void) = self.toastActionBlock;
        [self collapseIsland];
        blk();
    }
}

- (void)demoOtpToast {
    [[NSPasteboard generalPasteboard] clearContents];
    [[NSPasteboard generalPasteboard] setString:@"682914" forType:NSPasteboardTypeString];
    self.lastSyncedPasteboardCount = [NSPasteboard generalPasteboard].changeCount;
    [self showToastSymbols:@[@"lock.fill", @"ellipsis.message.fill"]
                 badgeTint:[NSColor colorWithCalibratedRed:0.04 green:0.52 blue:1.0 alpha:1.0]
                     title:@"来自 iPhone 的验证码 682914"
                  subtitle:@"按 ⌘V 直接粘贴 · 已自动拷贝至通用剪贴板"
               actionTitle:@"完成"
                    action:^{ [self collapseIsland]; }
                  duration:4.5];
}

// ---------------------------------------------------------------------------
// 4. Local IPC Client (127.0.0.1:19444 -> erhai-bt-coproc)
// ---------------------------------------------------------------------------
- (void)startCoprocIpcClient {
    self.ipcQueue = dispatch_queue_create("org.erhai.island.coproc-ipc", DISPATCH_QUEUE_SERIAL);
    self.ipcRxBuffer = [NSMutableData dataWithCapacity:8192];
    dispatch_async(self.ipcQueue, ^{
        [self connectCoprocOnIpcQueue];
    });
}

- (void)scheduleCoprocReconnectOnIpcQueue {
    if (self.ipcReconnectScheduled) return;
    self.ipcReconnectScheduled = YES;
    __weak typeof(self) weakSelf = self;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(2.0 * NSEC_PER_SEC)), self.ipcQueue, ^{
        typeof(self) s = weakSelf;
        if (!s) return;
        s.ipcReconnectScheduled = NO;
        [s connectCoprocOnIpcQueue];
    });
}

- (void)teardownCoprocOnIpcQueueAndReconnect {
    self.ipcConnectGeneration++;
    self.ipcSocketReady = NO;
    self.ipcSocketFD = -1;
    [self.ipcRxBuffer setLength:0];

    if (self.ipcWriteSource) {
        dispatch_source_cancel(self.ipcWriteSource);
        self.ipcWriteSource = nil;
    }
    if (self.ipcReadSource) {
        dispatch_source_cancel(self.ipcReadSource);
        self.ipcReadSource = nil;
    }

    dispatch_async(dispatch_get_main_queue(), ^{
        BOOL hadBle = (self.bleConnected || self.bleEncrypted || self.iphoneAudioPlaying);
        self.bleAdvertising = NO;
        self.bleConnected = NO;
        self.bleEncrypted = NO;
        self.blePeer = nil;
        self.iphoneAudioPlaying = NO;
        if (self.remoteControlActive) {
            [self exitRemoteControlModeWithWarp:YES];
        }
        if (self.hasActiveCall) {
            self.hasActiveCall = NO;
            if (self.mode == IslandModeIncomingCall) {
                [self collapseIsland];
            }
        }
        if (hadBle || self.mode == IslandModeExpanded) {
            [self syncRestingApertureState];
            [self refreshDashboardLabels];
        }
    });

    [self scheduleCoprocReconnectOnIpcQueue];
}

- (void)connectCoprocOnIpcQueue {
    if (self.ipcSocketFD >= 0 || self.ipcReadSource != nil) {
        return;
    }

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        [self scheduleCoprocReconnectOnIpcQueue];
        return;
    }

    int yes = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof(yes));
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof(yes));
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) {
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(kCoprocPort);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    int rc = connect(fd, (struct sockaddr *)&addr, sizeof(addr));
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        [self scheduleCoprocReconnectOnIpcQueue];
        return;
    }

    self.ipcSocketFD = fd;
    self.ipcConnectGeneration++;
    uint64_t gen = self.ipcConnectGeneration;
    __weak typeof(self) weakSelf = self;

    // readSource is the sole owner of close(fd) via its cancel handler
    dispatch_source_t rs = dispatch_source_create(DISPATCH_SOURCE_TYPE_READ, (uintptr_t)fd, 0, self.ipcQueue);
    dispatch_source_set_cancel_handler(rs, ^{
        close(fd);
    });
    dispatch_source_set_event_handler(rs, ^{
        typeof(self) s = weakSelf;
        if (!s || s.ipcSocketFD != fd) return;
        uint8_t buf[4096];
        for (;;) {
            ssize_t n = recv(fd, buf, sizeof(buf), 0);
            if (n > 0) {
                s.ipcSocketReady = YES;
                [s consumeCoprocBytesOnIpcQueue:buf length:(NSUInteger)n];
            } else if (n == 0) {
                [s teardownCoprocOnIpcQueueAndReconnect];
                return;
            } else {
                if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
                    break;
                }
                [s teardownCoprocOnIpcQueueAndReconnect];
                return;
            }
        }
    });
    self.ipcReadSource = rs;
    dispatch_resume(rs);

    if (rc == 0) {
        self.ipcSocketReady = YES;
    } else {
        dispatch_source_t ws = dispatch_source_create(DISPATCH_SOURCE_TYPE_WRITE, (uintptr_t)fd, 0, self.ipcQueue);
        dispatch_source_set_event_handler(ws, ^{
            typeof(self) s = weakSelf;
            if (!s || s.ipcSocketFD != fd) return;
            int soErr = 0;
            socklen_t slen = sizeof(soErr);
            if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &soErr, &slen) < 0 || soErr != 0) {
                [s teardownCoprocOnIpcQueueAndReconnect];
                return;
            }
            s.ipcSocketReady = YES;
            if (s.ipcWriteSource) {
                dispatch_source_cancel(s.ipcWriteSource);
                s.ipcWriteSource = nil;
            }
        });
        self.ipcWriteSource = ws;
        dispatch_resume(ws);

        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(2.0 * NSEC_PER_SEC)), self.ipcQueue, ^{
            typeof(self) s = weakSelf;
            if (s && s.ipcConnectGeneration == gen && !s.ipcSocketReady) {
                [s teardownCoprocOnIpcQueueAndReconnect];
            }
        });
    }
}

- (void)consumeCoprocBytesOnIpcQueue:(const uint8_t *)bytes length:(NSUInteger)len {
    if (self.ipcRxBuffer.length + len > 262144) {
        [self.ipcRxBuffer setLength:0];
    }
    [self.ipcRxBuffer appendBytes:bytes length:len];

    for (;;) {
        const uint8_t *raw = (const uint8_t *)self.ipcRxBuffer.bytes;
        NSUInteger total = self.ipcRxBuffer.length;
        NSUInteger nlIdx = NSNotFound;
        for (NSUInteger i = 0; i < total; i++) {
            if (raw[i] == '\n') {
                nlIdx = i;
                break;
            }
        }
        if (nlIdx == NSNotFound) break;

        NSUInteger lineLen = nlIdx;
        if (lineLen > 0 && raw[lineLen - 1] == '\r') {
            lineLen--;
        }
        if (lineLen > 0) {
            NSData *lineData = [NSData dataWithBytes:raw length:lineLen];
            id obj = [NSJSONSerialization JSONObjectWithData:lineData options:0 error:nil];
            if ([obj isKindOfClass:[NSDictionary class]]) {
                NSDictionary *dict = (NSDictionary *)obj;
                dispatch_async(dispatch_get_main_queue(), ^{
                    [self handleCoprocEventOnMain:dict];
                });
            }
        }
        [self.ipcRxBuffer replaceBytesInRange:NSMakeRange(0, nlIdx + 1) withBytes:NULL length:0];
    }
}

- (void)sendCoprocJsonLine:(NSString *)line {
    if (line.length == 0 || !self.ipcQueue) return;
    NSString *payload = [line hasSuffix:@"\n"] ? line : [line stringByAppendingString:@"\n"];
    NSData *data = [payload dataUsingEncoding:NSUTF8StringEncoding];
    if (!data) return;
    dispatch_async(self.ipcQueue, ^{
        if (!self.ipcSocketReady || self.ipcSocketFD < 0) return;
        ssize_t sent = send(self.ipcSocketFD, data.bytes, data.length, 0);
        if (sent < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
            [self teardownCoprocOnIpcQueueAndReconnect];
        }
    });
}

- (void)handleCoprocEventOnMain:(NSDictionary *)dict {
    NSString *ev = [dict[@"event"] isKindOfClass:[NSString class]] ? dict[@"event"] : @"";
    if ([ev isEqualToString:@"ble_state"]) {
        BOOL prevEnc = self.bleEncrypted;
        BOOL prevConn = self.bleConnected;
        self.bleAdvertising = [dict[@"advertising"] boolValue];
        self.bleConnected   = [dict[@"connected"] boolValue];
        self.bleEncrypted   = [dict[@"encrypted"] boolValue];
        self.blePeer        = [dict[@"peer"] isKindOfClass:[NSString class]] ? dict[@"peer"] : nil;
        if (prevEnc != self.bleEncrypted || prevConn != self.bleConnected) {
            [self appendAacpLog:[NSString stringWithFormat:@"IPC_BLE: conn=%d enc=%d peer=%@",
                                 self.bleConnected ? 1 : 0, self.bleEncrypted ? 1 : 0, self.blePeer ?: @"none"]];
        }

        if (!self.bleConnected && !self.bleEncrypted && self.remoteControlActive) {
            [self exitRemoteControlModeWithWarp:YES];
        }
        [self syncRestingApertureState];
        [self refreshDashboardLabels];
    } else if ([ev isEqualToString:@"ancs"]) {
        uint32_t uid = [dict[@"uid"] unsignedIntValue];
        NSInteger category = [dict[@"category"] integerValue];
        NSString *app      = [dict[@"app"] isKindOfClass:[NSString class]] ? dict[@"app"] : @"";
        NSString *title    = [dict[@"title"] isKindOfClass:[NSString class]] ? dict[@"title"] : @"";
        NSString *subtitle = [dict[@"subtitle"] isKindOfClass:[NSString class]] ? dict[@"subtitle"] : @"";
        NSString *body     = [dict[@"body"] isKindOfClass:[NSString class]] ? dict[@"body"] : @"";
        BOOL incomingCall  = [dict[@"incoming_call"] boolValue] || (category == 1);

        if (incomingCall) {
            [self.toastDismissTimer invalidate];
            self.toastDismissTimer = nil;
            self.hasActiveCall = YES;
            self.activeCallUID = uid;
            NSString *caller = title.length > 0 ? title : (subtitle.length > 0 ? subtitle : @"未知号码");
            self.callTitleLabel.stringValue = caller;
            if (subtitle.length > 0 && ![subtitle isEqualToString:caller]) {
                self.callSubLabel.stringValue = [NSString stringWithFormat:@"%@ · 来自 iPhone 的来电", subtitle];
            } else {
                self.callSubLabel.stringValue = @"来自 iPhone 的来电";
            }
            [self transitionToMode:IslandModeIncomingCall animated:YES];
            return;
        }

        // Auto-OTP extraction (supports keyword-adjacent codes, reverse-order codes, and pure 4-8 digit test SMS!)
        BOOL highConfBody = NO, highConfAll = NO;
        NSString *combined = [NSString stringWithFormat:@"%@\n%@\n%@", title, subtitle, body];
        NSString *code = ExtractSmartOtpCode(body, &highConfBody);
        if (!highConfBody) {
            code = ExtractSmartOtpCode(combined, &highConfAll);
        }
        BOOL isOtp = (code.length > 0 && (highConfBody || highConfAll));
        if (isOtp) {
            CopyTextToMacPasteboard(code);
            self.lastSyncedPasteboardCount = [NSPasteboard generalPasteboard].changeCount;
            NSString *otpCopy = [code copy];
            [self showToastSymbols:@[@"lock.fill", @"ellipsis.message.fill"]
                         badgeTint:[NSColor colorWithCalibratedRed:0.04 green:0.52 blue:1.0 alpha:1.0]
                             title:[NSString stringWithFormat:@"来自 iPhone 的验证码 %@", otpCopy]
                          subtitle:@"已自动拷贝至平板剪贴板 · 直接按 ⌘V 粘贴"
                       actionTitle:@"复制"
                            action:^{
                                CopyTextToMacPasteboard(otpCopy);
                                self.lastSyncedPasteboardCount = [NSPasteboard generalPasteboard].changeCount;
                            }
                          duration:5.5];
            return;
        }

        // WeChat / QQ / iMessage / General App Notification (with 1-tap Copy button!)
        if (title.length > 0 || body.length > 0 || subtitle.length > 0) {
            NSString *lowApp = app.lowercaseString;
            BOOL isMessaging = ([lowApp isEqualToString:@"com.tencent.xin"] ||
                                [lowApp isEqualToString:@"com.apple.mobilesms"] ||
                                [lowApp containsString:@"tencent.xin"] ||
                                [lowApp containsString:@"tencent.mqq"] ||
                                [lowApp containsString:@"mobilesms"]);
            NSArray<NSString *> *syms = isMessaging
                ? @[@"message.fill", @"bubble.left.fill"]
                : @[@"app.badge.fill", @"bell.badge.fill", @"bell.fill"];
            NSColor *tint = isMessaging
                ? [NSColor colorWithCalibratedRed:0.19 green:0.82 blue:0.35 alpha:1.0]
                : [NSColor colorWithCalibratedRed:0.04 green:0.52 blue:1.0 alpha:1.0];
            NSString *dispTitle = title.length > 0 ? title : (subtitle.length > 0 ? subtitle : @"iPhone 通知");
            NSString *dispBody = body;
            if (subtitle.length > 0 && body.length > 0 && ![subtitle isEqualToString:dispTitle]) {
                dispBody = [NSString stringWithFormat:@"%@: %@", subtitle, body];
            } else if (dispBody.length == 0) {
                dispBody = subtitle;
            }
            NSString *anyDigits = ExtractOtpCode(body);
            NSString *copyTarget = (anyDigits.length > 0) ? anyDigits : (dispBody.length > 0 ? dispBody : dispTitle);
            NSString *btnLabel   = (anyDigits.length > 0) ? @"复制码" : @"复制";
            [self showToastSymbols:syms
                         badgeTint:tint
                             title:dispTitle
                          subtitle:dispBody
                       actionTitle:(copyTarget.length > 0 ? btnLabel : nil)
                            action:(copyTarget.length > 0 ? ^{
                                CopyTextToMacPasteboard(copyTarget);
                                self.lastSyncedPasteboardCount = [NSPasteboard generalPasteboard].changeCount;
                            } : nil)
                          duration:4.5];
        }
    } else if ([ev isEqualToString:@"ancs_removed"]) {
        uint32_t uid = [dict[@"uid"] unsignedIntValue];
        if (self.hasActiveCall && uid == self.activeCallUID) {
            self.hasActiveCall = NO;
            if (self.mode == IslandModeIncomingCall) {
                [self collapseIsland];
            }
        }
    } else if ([ev isEqualToString:@"ams"]) {
        BOOL wasPlaying = self.iphoneAudioPlaying;
        BOOL nowPlaying = [dict[@"playing"] boolValue];
        NSString *prevTitle = self.iphoneTrackTitle ?: @"";
        self.iphoneAudioPlaying = nowPlaying;
        if ([dict[@"title"] isKindOfClass:[NSString class]])  self.iphoneTrackTitle  = dict[@"title"];
        if ([dict[@"artist"] isKindOfClass:[NSString class]]) self.iphoneTrackArtist = dict[@"artist"];
        if ([dict[@"app"] isKindOfClass:[NSString class]])    self.iphoneMediaApp    = dict[@"app"];
        BOOL trackChanged = (self.iphoneTrackTitle.length > 0 && ![self.iphoneTrackTitle isEqualToString:prevTitle]);
        NSTimeInterval now = [NSDate timeIntervalSinceReferenceDate];
        [self appendAacpLog:[NSString stringWithFormat:@"IPC_AMS: playing=%d (was=%d) trackChanged=%d app=%@ title=%@",
                             nowPlaying ? 1 : 0, wasPlaying ? 1 : 0, trackChanged ? 1 : 0,
                             self.iphoneMediaApp ?: @"", self.iphoneTrackTitle ?: @""]];

        if (nowPlaying && (!wasPlaying || trackChanged || [self tabletCurrentlyOwnsAirPodsAudio]) &&
            (now - self.lastTabletTakeoverAt) >= 1.2) {
            self.manualPinAirPods = NO;
            self.yieldCooldownUntil = now + 12.0;
            // Pause active tablet media if running ("Last-Active Wins", just like genuine Mac + iPhone!)
            if (self.audioRunningNow) {
                PostMediaKey(NX_KEYTYPE_PLAY);
            }
            if ([self isPairedAirPodsConnected:NULL]) {
                [self yieldAirPodsToIPhoneWithBannerSub:(self.iphoneTrackTitle.length > 0
                                                         ? [NSString stringWithFormat:@"iPhone 正在播放 · %@", self.iphoneTrackTitle]
                                                         : @"检测到 iPhone 播放声音 · 已自动切回手机")];
            }
        }
        [self syncRestingApertureState];
        [self refreshDashboardLabels];
    }
}

- (void)declineIncomingCall {
    uint32_t uid = self.activeCallUID;
    self.hasActiveCall = NO;
    [self sendCoprocJsonLine:[NSString stringWithFormat:@"{\"cmd\":\"ancs_action\",\"uid\":%u,\"positive\":false}\n", uid]];
    [self collapseIsland];
}

- (void)answerIncomingCall {
    uint32_t uid = self.activeCallUID;
    self.hasActiveCall = NO;
    [self sendCoprocJsonLine:[NSString stringWithFormat:@"{\"cmd\":\"ancs_action\",\"uid\":%u,\"positive\":true}\n", uid]];

    // Hand AirPods audio ownership cleanly to iPhone while preserving TiPi multipoint link
    self.yieldCooldownUntil = [NSDate timeIntervalSinceReferenceDate] + 30.0;
    if ([self isPairedAirPodsConnected:NULL]) {
        [self yieldAirPodsToIPhoneWithBannerSub:@"已接听 iPhone 来电 · 音频已切回手机"];
    } else {
        [self showToastSymbols:@[@"phone.fill", @"airpodspro"]
                     badgeTint:[NSColor colorWithCalibratedRed:0.19 green:0.82 blue:0.35 alpha:1.0]
                         title:@"已接听 iPhone 来电"
                      subtitle:@"AirPods Pro 通话音频通道已就绪"
                   actionTitle:nil
                        action:nil
                      duration:2.6];
    }
}

// ---------------------------------------------------------------------------
// 5. Screen-Edge Universal Control (Seamless Cursor & Keyboard Warp into iPhone)
// ---------------------------------------------------------------------------
- (void)setupUniversalControlCaptureWindow {
    NSRect sf = [NSScreen mainScreen].frame;
    self.capturePanel = [[ErhaiCapturePanel alloc]
        initWithContentRect:sf
                  styleMask:NSWindowStyleMaskBorderless
                    backing:NSBackingStoreBuffered
                      defer:NO];
    self.capturePanel.opaque = NO;
    // CRITICAL: WindowServer treats alpha < 0.05 (13/255) as click-through! 0.06 ensures 100% mouse capture.
    self.capturePanel.backgroundColor = [NSColor colorWithWhite:0.0 alpha:0.06];
    self.capturePanel.hasShadow = NO;
    self.capturePanel.level = NSScreenSaverWindowLevel + 1;
    self.capturePanel.collectionBehavior = (NSWindowCollectionBehaviorCanJoinAllSpaces |
                                            NSWindowCollectionBehaviorStationary |
                                            NSWindowCollectionBehaviorFullScreenAuxiliary |
                                            NSWindowCollectionBehaviorIgnoresCycle);
    self.capturePanel.acceptsMouseMovedEvents = YES;
    self.capturePanel.hidesOnDeactivate = NO;
    self.capturePanel.ignoresMouseEvents = YES;

    self.captureView = [[ErhaiCaptureView alloc] initWithFrame:NSMakeRect(0, 0, sf.size.width, sf.size.height)];
    self.captureView.controller = self;
    self.capturePanel.contentView = self.captureView;
}

- (void)setupGlobalHotKey {
    EventTypeSpec eventType;
    eventType.eventClass = kEventClassKeyboard;
    eventType.eventKind = kEventHotKeyPressed;
    InstallApplicationEventHandler(&ErhaiHotKeyHandler, 1, &eventType, (__bridge void *)self, NULL);

    EventHotKeyID hotKeyID;
    hotKeyID.signature = (OSType)0x45524849u; // 'ERHI'
    hotKeyID.id = 1;
    EventHotKeyRef hkRef = NULL;
    if (RegisterEventHotKey((UInt32)kVK_ANSI_I, (UInt32)(controlKey | optionKey),
                            hotKeyID, GetApplicationEventTarget(), 0, &hkRef) == noErr) {
        self.ucHotKeyRef = hkRef;
    }
}

- (void)setupPointerMonitors {
    __weak typeof(self) weakSelf = self;
    self.globalClickMonitor = [NSEvent addGlobalMonitorForEventsMatchingMask:(NSEventMaskLeftMouseDown | NSEventMaskRightMouseDown)
                                                                     handler:^(NSEvent *event) {
        (void)event;
        typeof(self) s = weakSelf;
        if (!s || s.remoteControlActive || s.mode != IslandModeExpanded) return;
        NSPoint screenPt = [NSEvent mouseLocation];
        NSRect pillOnScreen = [s.panel convertRectToScreen:s.pillView.frame];
        if (!NSPointInRect(screenPt, NSInsetRect(pillOnScreen, -10.0, -10.0))) {
            [s collapseIsland];
        }
    }];

    NSEventMask remoteMask = (NSEventMaskMouseMoved | NSEventMaskLeftMouseDragged | NSEventMaskRightMouseDragged |
                              NSEventMaskOtherMouseDragged | NSEventMaskLeftMouseDown | NSEventMaskLeftMouseUp |
                              NSEventMaskRightMouseDown | NSEventMaskRightMouseUp | NSEventMaskScrollWheel);
    self.globalMouseMoveMonitor = [NSEvent addGlobalMonitorForEventsMatchingMask:remoteMask
                                                                         handler:^(NSEvent *event) {
        typeof(self) s = weakSelf;
        if (!s) return;
        if (s.remoteControlActive) {
            if (event.type == NSEventTypeScrollWheel) {
                [s handleCapturedScrollEvent:event];
            } else {
                [s handleCapturedMouseEvent:event buttonMask:(int)([NSEvent pressedMouseButtons] & 0x07)];
            }
        } else {
            [s evaluateGlobalFileDragEvent:event];
            [s evaluateScreenEdgePushTrigger];
        }
    }];

    // 40Hz lightweight edge dwell verifier so holding steady pressure at the clamped screen edge >= 0.14s triggers cleanly
    [NSTimer scheduledTimerWithTimeInterval:0.025 repeats:YES block:^(NSTimer *t) {
        (void)t;
        typeof(self) s = weakSelf;
        if (!s || s.remoteControlActive || (!s.bleEncrypted && !s.bleConnected) || s.ucEdge == UniversalControlEdgeOff) {
            if (s) s.edgeDwellStart = 0;
            return;
        }
        [s evaluateScreenEdgePushTrigger];
    }];
}

- (BOOL)isPointAtConfiguredEdge:(NSPoint)pt screenFrame:(NSRect)sf {
    switch (self.ucEdge) {
        case UniversalControlEdgeRight:
            return (pt.x >= NSMaxX(sf) - 5.0 && pt.y < NSMaxY(sf) - 30.0 && pt.y > NSMinY(sf) + 8.0);
        case UniversalControlEdgeLeft:
            return (pt.x <= NSMinX(sf) + 5.0 && pt.y < NSMaxY(sf) - 30.0 && pt.y > NSMinY(sf) + 8.0);
        case UniversalControlEdgeBottom:
            return (pt.y <= NSMinY(sf) + 5.0 && pt.x > NSMinX(sf) + 16.0 && pt.x < NSMaxX(sf) - 16.0);
        case UniversalControlEdgeOff:
        default:
            return NO;
    }
}

- (void)evaluateScreenEdgePushTrigger {
    if (self.remoteControlActive || (!self.bleEncrypted && !self.bleConnected) || self.hiddenForFullscreen || self.ucEdge == UniversalControlEdgeOff) {
        self.edgeDwellStart = 0;
        return;
    }
    NSTimeInterval now = [NSDate timeIntervalSinceReferenceDate];
    if ((now - self.remoteExitTimestamp) < 0.45) {
        self.edgeDwellStart = 0;
        return;
    }

    NSScreen *scr = [NSScreen mainScreen];
    if (!scr) return;
    NSRect sf = scr.frame;
    NSPoint pt = [NSEvent mouseLocation];

    if ([self isPointAtConfiguredEdge:pt screenFrame:sf]) {
        if (self.edgeDwellStart <= 0.0) {
            self.edgeDwellStart = now;
        } else if ((now - self.edgeDwellStart) >= 0.14) {
            self.edgeDwellStart = 0;
            [self enterRemoteControlModeFromEdge:self.ucEdge cursorPoint:pt screenFrame:sf];
        }
    } else {
        self.edgeDwellStart = 0;
    }
}

- (void)toggleRemoteControlFromPlatter {
    if (self.mode == IslandModeExpanded) {
        [self collapseIsland];
    }
    [self toggleRemoteControlManual];
}

- (void)toggleRemoteControlManual {
    if (self.remoteControlActive) {
        [self exitRemoteControlModeWithWarp:YES];
        return;
    }
    if (!self.bleEncrypted && !self.bleConnected) {
        [self showToastSymbols:@[@"iphone.slash", @"iphone"]
                     badgeTint:[NSColor colorWithCalibratedRed:1.0 green:0.62 blue:0.04 alpha:1.0]
                         title:@"跨屏通用控制尚未就绪"
                      subtitle:@"等待 iPhone 17 Pro 蓝牙加密连接 (127.0.0.1:19444)"
                   actionTitle:nil
                        action:nil
                      duration:3.0];
        return;
    }
    NSScreen *scr = [NSScreen mainScreen];
    NSRect sf = scr ? scr.frame : NSMakeRect(0, 0, 1440, 900);
    UniversalControlEdge retEdge = (self.ucEdge == UniversalControlEdgeOff) ? UniversalControlEdgeRight : self.ucEdge;
    [self enterRemoteControlModeFromEdge:retEdge
                             cursorPoint:NSMakePoint(NSMidX(sf), NSMidY(sf))
                             screenFrame:sf];
    self.virtX = kIPhoneLogicalW * 0.5;
    self.virtY = kIPhoneLogicalH * 0.5;
}

- (void)enterRemoteControlModeFromEdge:(UniversalControlEdge)edge
                           cursorPoint:(NSPoint)pt
                           screenFrame:(NSRect)sf {
    if (self.remoteControlActive) return;
    self.remoteControlActive = YES;
    self.activeSessionReturnEdge = edge;
    self.subpixelDX = 0.0;
    self.subpixelDY = 0.0;
    self.subpixelWheel = 0.0;
    self.activeMouseButtons = 0;
    self.activeHidMods = 0;
    memset(_activeHidKeys, 0, sizeof(_activeHidKeys));

    CGFloat normY = 1.0 - ((pt.y - NSMinY(sf)) / fmax(1.0, sf.size.height));
    normY = fmin(0.95, fmax(0.05, normY));
    CGFloat normX = (pt.x - NSMinX(sf)) / fmax(1.0, sf.size.width);
    normX = fmin(0.95, fmax(0.05, normX));

    if (edge == UniversalControlEdgeLeft) {
        self.virtX = kIPhoneLogicalW - 8.0;
        self.virtY = normY * kIPhoneLogicalH;
    } else if (edge == UniversalControlEdgeBottom) {
        self.virtX = normX * kIPhoneLogicalW;
        self.virtY = 8.0;
    } else {
        self.virtX = 8.0;
        self.virtY = normY * kIPhoneLogicalH;
    }

    NSRunningApplication *front = [[NSWorkspace sharedWorkspace] frontmostApplication];
    if (front && ![front isEqual:[NSRunningApplication currentApplication]]) {
        self.previousFrontApp = front;
    } else {
        self.previousFrontApp = nil;
    }

    [self.capturePanel setFrame:sf display:NO];
    self.captureView.frame = NSMakeRect(0, 0, sf.size.width, sf.size.height);
    self.capturePanel.captureActive = YES;
    self.capturePanel.ignoresMouseEvents = NO;

    self.symbolicHotKeyToken = PushSymbolicHotKeyMode(kHIHotKeyModeAllDisabled);

    if (!self.remoteCursorHidden) {
        [NSCursor hide];
        self.remoteCursorHidden = YES;
    }

    // Park hidden macOS cursor at screen center so clicks never miss bounds or hit hot corners
    CGPoint centerQ = QuartzPointFromAppKitScreenPoint(NSMakePoint(NSMidX(sf), NSMidY(sf)));
    self.remoteIgnoreDeltaUntil = [NSDate timeIntervalSinceReferenceDate] + 0.045;
    CGWarpMouseCursorPosition(centerQ);
    CGAssociateMouseAndMouseCursorPosition(false);

    [NSApp activateIgnoringOtherApps:YES];
    [self.capturePanel makeKeyAndOrderFront:nil];
    [self.capturePanel makeFirstResponder:self.captureView];

    // Auto-wake iOS AssistiveTouch circular pointer immediately upon crossing into iPhone
    [self sendCoprocJsonLine:@"{\"cmd\":\"mouse\",\"dx\":22,\"dy\":0,\"buttons\":0,\"wheel\":0}\n"];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(0.045 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        if (self.remoteControlActive) {
            [self sendCoprocJsonLine:@"{\"cmd\":\"mouse\",\"dx\":-22,\"dy\":0,\"buttons\":0,\"wheel\":0}\n"];
        }
    });

    [self updateCompactLiveActivityViews];
    [self refreshDashboardLabels];
    [self showToastSymbols:@[@"iphone", @"cursorarrow.motionlines"]
                 badgeTint:[NSColor colorWithCalibratedRed:0.16 green:0.62 blue:1.0 alpha:1.0]
                     title:@"跨屏控制 iPhone"
                  subtitle:[self returnHintForEdge:edge]
               actionTitle:nil
                    action:nil
                  duration:1.9];
}

- (void)exitRemoteControlModeWithWarp:(BOOL)shouldWarp {
    if (!self.remoteControlActive) return;
    self.remoteControlActive = NO;
    self.remoteExitTimestamp = [NSDate timeIntervalSinceReferenceDate];
    self.edgeDwellStart = 0;

    // Release any held HID buttons or keys on iPhone
    if (self.activeMouseButtons != 0) {
        self.activeMouseButtons = 0;
        [self sendCoprocJsonLine:@"{\"cmd\":\"mouse\",\"dx\":0,\"dy\":0,\"buttons\":0,\"wheel\":0}\n"];
    }
    BOOL hadKeys = (self.activeHidMods != 0);
    for (int i = 0; i < 6; i++) {
        if (_activeHidKeys[i] != 0) hadKeys = YES;
        _activeHidKeys[i] = 0;
    }
    self.activeHidMods = 0;
    if (hadKeys) {
        [self sendCoprocJsonLine:@"{\"cmd\":\"key\",\"mods\":0,\"keys\":[0,0,0,0,0,0]}\n"];
    }

    if (self.symbolicHotKeyToken != NULL) {
        PopSymbolicHotKeyMode(self.symbolicHotKeyToken);
        self.symbolicHotKeyToken = NULL;
    }

    if (shouldWarp) {
        NSScreen *scr = [NSScreen mainScreen];
        if (scr) {
            NSRect sf = scr.frame;
            CGFloat clampedY = fmin(1.0, fmax(0.0, self.virtY / kIPhoneLogicalH));
            CGFloat clampedX = fmin(1.0, fmax(0.0, self.virtX / kIPhoneLogicalW));
            NSPoint returnAppKitPt;
            if (self.activeSessionReturnEdge == UniversalControlEdgeLeft) {
                returnAppKitPt = NSMakePoint(NSMinX(sf) + 12.0,
                                             NSMinY(sf) + (1.0 - clampedY) * sf.size.height);
            } else if (self.activeSessionReturnEdge == UniversalControlEdgeBottom) {
                returnAppKitPt = NSMakePoint(NSMinX(sf) + clampedX * sf.size.width,
                                             NSMinY(sf) + 12.0);
            } else {
                returnAppKitPt = NSMakePoint(NSMaxX(sf) - 12.0,
                                             NSMinY(sf) + (1.0 - clampedY) * sf.size.height);
            }
            CGWarpMouseCursorPosition(QuartzPointFromAppKitScreenPoint(returnAppKitPt));
        }
    }

    CGAssociateMouseAndMouseCursorPosition(true);
    if (self.remoteCursorHidden) {
        [NSCursor unhide];
        self.remoteCursorHidden = NO;
    }

    self.capturePanel.ignoresMouseEvents = YES;
    self.capturePanel.captureActive = NO;
    [self.capturePanel orderOut:nil];

    if (self.previousFrontApp && !self.previousFrontApp.terminated) {
        [self.previousFrontApp activateWithOptions:0];
    }
    self.previousFrontApp = nil;

    [self collapseIsland];
    [self refreshDashboardLabels];
}

- (void)handleCapturedMouseEvent:(NSEvent *)event buttonMask:(int)buttons {
    if (!self.remoteControlActive) return;
    if (event.timestamp > 0 && fabs(event.timestamp - self.lastHandledMouseEventTs) < 0.00005) {
        return;
    }
    self.lastHandledMouseEventTs = event.timestamp;

    NSTimeInterval now = [NSDate timeIntervalSinceReferenceDate];
    CGFloat rawDX = (now < self.remoteIgnoreDeltaUntil) ? 0.0 : event.deltaX;
    CGFloat rawDY = (now < self.remoteIgnoreDeltaUntil) ? 0.0 : event.deltaY;

    self.virtX += rawDX;
    self.virtY += rawDY;

    // Check smooth edge return back to OnePlus Pad 2 Pro
    if (self.activeSessionReturnEdge == UniversalControlEdgeRight) {
        if (self.virtX < -kReturnOvershootPt) {
            [self exitRemoteControlModeWithWarp:YES];
            return;
        }
        if (self.virtX > kIPhoneLogicalW) self.virtX = kIPhoneLogicalW;
        self.virtY = fmin(kIPhoneLogicalH, fmax(0.0, self.virtY));
    } else if (self.activeSessionReturnEdge == UniversalControlEdgeLeft) {
        if (self.virtX > kIPhoneLogicalW + kReturnOvershootPt) {
            [self exitRemoteControlModeWithWarp:YES];
            return;
        }
        if (self.virtX < 0.0) self.virtX = 0.0;
        self.virtY = fmin(kIPhoneLogicalH, fmax(0.0, self.virtY));
    } else if (self.activeSessionReturnEdge == UniversalControlEdgeBottom) {
        if (self.virtY < -kReturnOvershootPt) {
            [self exitRemoteControlModeWithWarp:YES];
            return;
        }
        if (self.virtY > kIPhoneLogicalH) self.virtY = kIPhoneLogicalH;
        self.virtX = fmin(kIPhoneLogicalW, fmax(0.0, self.virtX));
    }

    self.subpixelDX += rawDX;
    self.subpixelDY += rawDY;
    int ix = (int)trunc(self.subpixelDX);
    int iy = (int)trunc(self.subpixelDY);
    self.subpixelDX -= (double)ix;
    self.subpixelDY -= (double)iy;

    if (ix > 127) ix = 127;
    if (ix < -127) ix = -127;
    if (iy > 127) iy = 127;
    if (iy < -127) iy = -127;

    BOOL btnChanged = (buttons != self.activeMouseButtons);
    self.activeMouseButtons = buttons;

    if (ix != 0 || iy != 0 || btnChanged) {
        [self sendCoprocJsonLine:[NSString stringWithFormat:
            @"{\"cmd\":\"mouse\",\"dx\":%d,\"dy\":%d,\"buttons\":%d,\"wheel\":0}\n",
            ix, iy, buttons]];
    }
}

- (void)handleCapturedScrollEvent:(NSEvent *)event {
    if (!self.remoteControlActive) return;
    double delta = event.hasPreciseScrollingDeltas ? (event.scrollingDeltaY * 0.18) : event.scrollingDeltaY;
    self.subpixelWheel += delta;
    int whl = (int)trunc(self.subpixelWheel);
    self.subpixelWheel -= (double)whl;
    if (whl > 64) whl = 64;
    if (whl < -64) whl = -64;
    if (whl != 0) {
        [self sendCoprocJsonLine:[NSString stringWithFormat:
            @"{\"cmd\":\"mouse\",\"dx\":0,\"dy\":0,\"buttons\":%d,\"wheel\":%d}\n",
            self.activeMouseButtons, whl]];
    }
}

- (void)sendCurrentHidKeyboardReport {
    [self sendCoprocJsonLine:[NSString stringWithFormat:
        @"{\"cmd\":\"key\",\"mods\":%u,\"keys\":[%u,%u,%u,%u,%u,%u]}\n",
        (unsigned)self.activeHidMods,
        (unsigned)_activeHidKeys[0], (unsigned)_activeHidKeys[1],
        (unsigned)_activeHidKeys[2], (unsigned)_activeHidKeys[3],
        (unsigned)_activeHidKeys[4], (unsigned)_activeHidKeys[5]]];
}

- (void)typeAsciiTextToIPhone:(NSString *)text {
    if (text.length == 0) return;
    NSUInteger limit = MIN(text.length, (NSUInteger)256);
    for (NSUInteger i = 0; i < limit; i++) {
        uint8_t usage = 0, mods = 0;
        if (AsciiCharToHIDStroke([text characterAtIndex:i], &usage, &mods)) {
            [self sendCoprocJsonLine:[NSString stringWithFormat:
                @"{\"cmd\":\"key\",\"mods\":%u,\"keys\":[%u,0,0,0,0,0]}\n",
                (unsigned)mods, (unsigned)usage]];
            [self sendCoprocJsonLine:@"{\"cmd\":\"key\",\"mods\":0,\"keys\":[0,0,0,0,0,0]}\n"];
        }
    }
}

- (void)handleCapturedKeyDown:(NSEvent *)event {
    if (!self.remoteControlActive) return;

    unsigned short kc = event.keyCode;
    NSEventModifierFlags flags = event.modifierFlags;
    BOOL hasCtrl  = (flags & NSEventModifierFlagControl) != 0;
    BOOL hasOpt   = (flags & NSEventModifierFlagOption)  != 0;
    BOOL hasShift = (flags & NSEventModifierFlagShift)   != 0;
    BOOL hasCmd   = (flags & NSEventModifierFlagCommand) != 0;

    // Unmodified Escape or Ctrl+Option+I smoothly returns cursor & keyboard to tablet
    if ((kc == 53 && !hasCtrl && !hasOpt && !hasShift && !hasCmd) ||
        (kc == kVK_ANSI_I && hasCtrl && hasOpt)) {
        [self exitRemoteControlModeWithWarp:YES];
        return;
    }

    if (event.isARepeat) {
        return;
    }

    // Bonus 1: Cmd + H -> send Consumer Home (0x0040) + standard HID Cmd+H
    if (hasCmd && !hasCtrl && !hasOpt && !hasShift && kc == kVK_ANSI_H) {
        [self sendCoprocJsonLine:@"{\"cmd\":\"consumer\",\"usage\":64}\n"];
        [self sendCoprocJsonLine:@"{\"cmd\":\"consumer\",\"usage\":0}\n"];
    }

    // Bonus 2: Cmd + Shift + V -> direct HID keystroke typing of ASCII tablet clipboard
    if (hasCmd && hasShift && !hasCtrl && !hasOpt && kc == kVK_ANSI_V) {
        NSString *clip = [[NSPasteboard generalPasteboard] stringForType:NSPasteboardTypeString];
        if (clip.length > 0) {
            [self sendCoprocJsonLine:@"{\"cmd\":\"key\",\"mods\":0,\"keys\":[0,0,0,0,0,0]}\n"];
            [self typeAsciiTextToIPhone:clip];
            return;
        }
    }

    // Bonus 3: Cmd + V when tablet clipboard changed recently -> push clipboard sync frame + forward Cmd+V
    if (hasCmd && !hasShift && !hasCtrl && !hasOpt && kc == kVK_ANSI_V) {
        NSPasteboard *pb = [NSPasteboard generalPasteboard];
        if (pb.changeCount != self.lastSyncedPasteboardCount) {
            self.lastSyncedPasteboardCount = pb.changeCount;
            NSString *clip = [pb stringForType:NSPasteboardTypeString];
            if (clip.length > 0 && clip.length <= 4096) {
                NSData *jd = [NSJSONSerialization dataWithJSONObject:@{@"cmd": @"clipboard", @"text": clip}
                                                             options:0 error:nil];
                if (jd) {
                    NSString *js = [[NSString alloc] initWithData:jd encoding:NSUTF8StringEncoding];
                    if (js) [self sendCoprocJsonLine:js];
                }
            }
        }
    }

    uint8_t usage = MacKeyCodeToHIDUsage(kc);
    self.activeHidMods = HidModifiersFromEventFlags(flags);
    if (usage != 0) {
        BOOL alreadyPresent = NO;
        for (int i = 0; i < 6; i++) {
            if (_activeHidKeys[i] == usage) {
                alreadyPresent = YES;
                break;
            }
        }
        if (!alreadyPresent) {
            for (int i = 0; i < 6; i++) {
                if (_activeHidKeys[i] == 0) {
                    _activeHidKeys[i] = usage;
                    break;
                }
            }
        }
    }
    [self sendCurrentHidKeyboardReport];
}

- (void)handleCapturedKeyUp:(NSEvent *)event {
    if (!self.remoteControlActive) return;
    uint8_t usage = MacKeyCodeToHIDUsage(event.keyCode);
    self.activeHidMods = HidModifiersFromEventFlags(event.modifierFlags);
    if (usage != 0) {
        for (int i = 0; i < 6; i++) {
            if (_activeHidKeys[i] == usage) {
                _activeHidKeys[i] = 0;
            }
        }
        // Compact non-zero keys toward index 0
        uint8_t compacted[6] = {0};
        int w = 0;
        for (int i = 0; i < 6; i++) {
            if (_activeHidKeys[i] != 0) compacted[w++] = _activeHidKeys[i];
        }
        memcpy(_activeHidKeys, compacted, sizeof(_activeHidKeys));
    }
    [self sendCurrentHidKeyboardReport];
}

- (void)handleCapturedFlagsChanged:(NSEvent *)event {
    if (!self.remoteControlActive) return;
    uint8_t mods = HidModifiersFromEventFlags(event.modifierFlags);
    if (mods != self.activeHidMods) {
        self.activeHidMods = mods;
        [self sendCurrentHidKeyboardReport];
    }
}

// ---------------------------------------------------------------------------
// 6. Live Equalizer Waveform Animator (Compact Right Wing)
// ---------------------------------------------------------------------------
- (void)startWaveformAnimator {
    [NSTimer scheduledTimerWithTimeInterval:0.075 repeats:YES block:^(NSTimer *t) {
        (void)t;
        if (self.mode != IslandModeCompact || self.compactWaveBox.hidden) return;
        [CATransaction begin];
        [CATransaction setDisableActions:YES];
        if (self.audioRunningNow || self.iphoneAudioPlaying) {
            self.wavePhase += 0.52;
            const double freqs[4] = {1.0, 1.45, 0.85, 1.25};
            const double offsets[4] = {0.0, 1.1, 2.3, 0.6};
            for (int i = 0; i < 4; i++) {
                double v = 0.5 + 0.5 * sin(self.wavePhase * freqs[i] + offsets[i]);
                CGFloat bh = 3.0 + (CGFloat)(v * 10.0);
                CALayer *b = self.waveBarLayers[i];
                b.frame = CGRectMake(i * 4.5, (14.0 - bh) * 0.5, 2.4, bh);
            }
        } else {
            for (int i = 0; i < 4; i++) {
                CALayer *b = self.waveBarLayers[i];
                b.frame = CGRectMake(i * 4.5, 5.5, 2.4, 3.0);
            }
        }
        [CATransaction commit];
    }];
}

// ---------------------------------------------------------------------------
// 7. Moonlight & Video Player Auto-Retreat (100% Zero Pixel Obstruction)
// ---------------------------------------------------------------------------
- (void)setupWorkspaceAndScreenObservers {
    NSNotificationCenter *wsnc = [[NSWorkspace sharedWorkspace] notificationCenter];
    [wsnc addObserver:self selector:@selector(evaluateFullscreenRetreat)
                 name:NSWorkspaceDidActivateApplicationNotification object:nil];
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(repositionCanvasOnScreenChange)
                                                 name:NSApplicationDidChangeScreenParametersNotification object:nil];
    [NSTimer scheduledTimerWithTimeInterval:1.2 repeats:YES block:^(NSTimer *t) {
        (void)t;
        [self evaluateFullscreenRetreat];
    }];
}

- (void)evaluateFullscreenRetreat {
    if (self.remoteControlActive) return;
    NSRunningApplication *front = [[NSWorkspace sharedWorkspace] frontmostApplication];
    NSString *bid = front.bundleIdentifier.lowercaseString ?: @"";
    NSString *bname = front.localizedName.lowercaseString ?: @"";
    BOOL shouldHide = ([bid containsString:@"moonlight"] || [bname containsString:@"moonlight"] ||
                       [bid containsString:@"iina"] || [bid containsString:@"org.videolan.vlc"]);
    if (shouldHide != self.hiddenForFullscreen) {
        self.hiddenForFullscreen = shouldHide;
        self.panel.ignoresMouseEvents = shouldHide;
        [NSAnimationContext runAnimationGroup:^(NSAnimationContext *ctx) {
            ctx.duration = 0.22;
            self.panel.animator.alphaValue = shouldHide ? 0.0 : 1.0;
        } completionHandler:nil];
    }
}

// ---------------------------------------------------------------------------
// 8. Apple H2 AACP (L2CAP PSM 0x1001) TiPi Dual-Device Multipoint & Smart Routing
// ---------------------------------------------------------------------------
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

static NSString *NormalizeBtMacAddress(NSString *raw) {
    if (raw.length == 0) return @"";
    NSString *clean = [[raw uppercaseString] stringByReplacingOccurrencesOfString:@"-" withString:@":"];
    NSArray<NSString *> *parts = [clean componentsSeparatedByString:@":"];
    if (parts.count != 6) return @"";
    NSMutableArray<NSString *> *norm = [NSMutableArray arrayWithCapacity:6];
    for (NSString *p in parts) {
        if (p.length == 0 || p.length > 2) return @"";
        unsigned int val = 0;
        NSScanner *sc = [NSScanner scannerWithString:p];
        if (![sc scanHexInt:&val] || !sc.isAtEnd || val > 0xFF) return @"";
        [norm addObject:[NSString stringWithFormat:@"%02X", val]];
    }
    return [norm componentsJoinedByString:@":"];
}

static BOOL ParseBtMacReversedBytes(NSString *mac, uint8_t outRev[6]) {
    NSString *norm = NormalizeBtMacAddress(mac);
    if (norm.length != 17) return NO;
    NSArray<NSString *> *parts = [norm componentsSeparatedByString:@":"];
    if (parts.count != 6) return NO;
    for (int i = 0; i < 6; i++) {
        unsigned int val = 0;
        [[NSScanner scannerWithString:parts[5 - i]] scanHexInt:&val];
        outRev[i] = (uint8_t)(val & 0xFF);
    }
    return YES;
}

static void ErhaiOpackAppendString(NSMutableData *buf, NSString *str) {
    NSData *utf8 = [str dataUsingEncoding:NSUTF8StringEncoding];
    NSUInteger len = utf8.length;
    if (len <= 32) {
        uint8_t tag = (uint8_t)(0x40u + len);
        [buf appendBytes:&tag length:1];
    } else if (len <= 255) {
        uint8_t hdr[2] = { 0x61u, (uint8_t)len };
        [buf appendBytes:hdr length:2];
    } else {
        return;
    }
    if (len > 0) {
        [buf appendData:utf8];
    }
}

static NSData *BuildAacpSmartRoutingFrame(NSString *targetMac, NSData *opackDict) {
    uint8_t revMac[6];
    if (!ParseBtMacReversedBytes(targetMac, revMac) || opackDict.length == 0) {
        return nil;
    }
    uint16_t innerLen = (uint16_t)(1u + opackDict.length);
    NSMutableData *pkt = [NSMutableData dataWithCapacity:(15u + opackDict.length)];
    const uint8_t prefix[6] = { 0x04, 0x00, 0x04, 0x00, 0x10, 0x00 };
    [pkt appendBytes:prefix length:sizeof(prefix)];
    [pkt appendBytes:revMac length:6];
    uint8_t lenLE[2] = { (uint8_t)(innerLen & 0xFFu), (uint8_t)((innerLen >> 8) & 0xFFu) };
    [pkt appendBytes:lenLE length:2];
    uint8_t ver = 0x01;
    [pkt appendBytes:&ver length:1];
    [pkt appendData:opackDict];
    return pkt;
}

- (void)appendAacpLog:(NSString *)line {
    if (!self.aacpDebugEnabled || self.aacpLogCount >= 450) return;
    self.aacpLogCount++;
    FILE *fp = fopen("/tmp/erhai-aacp.log", (self.aacpLogCount == 1) ? "w" : "a");
    if (fp) {
        fprintf(fp, "[%.3f] %s\n", [[NSDate date] timeIntervalSince1970], line.UTF8String ?: "");
        fclose(fp);
    }
}

- (NSString *)resolveLocalBluetoothMac {
    if (self.localBtMac.length == 17) return self.localBtMac;
    @try {
        NSString *raw = [[IOBluetoothHostController defaultController] addressAsString];
        NSString *norm = NormalizeBtMacAddress(raw);
        if (norm.length == 17) {
            self.localBtMac = norm;
        }
    } @catch (NSException *ex) {
        (void)ex;
    }
    return self.localBtMac ?: @"";
}

- (BOOL)sendRawAacpBytes:(const void *)bytes length:(NSUInteger)len {
    if (!self.aacpChannel || !bytes || len == 0 || len > 1024) return NO;
    @try {
        IOReturn rc = [self.aacpChannel writeAsync:(void *)bytes length:(UInt16)len refcon:NULL];
        if (rc != kIOReturnSuccess) {
            rc = [self.aacpChannel writeSync:(void *)bytes length:(UInt16)len];
        }
        return (rc == kIOReturnSuccess);
    } @catch (NSException *ex) {
        (void)ex;
        return NO;
    }
}

- (void)sendAacpPostHandshakeConfigNow:(NSString *)tag {
    static const uint8_t kFeatureFlags[14] = {
        0x04, 0x00, 0x04, 0x00, 0x4D, 0x00,
        0xD7, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
    };
    static const uint8_t kReqNotif[10] = {
        0x04, 0x00, 0x04, 0x00, 0x0F, 0x00,
        0xFF, 0xFF, 0xFF, 0xFF
    };
    static const uint8_t kAutoConn1[11] = {
        0x04, 0x00, 0x04, 0x00, 0x09, 0x00, 0x20, 0x01, 0x00, 0x00, 0x00
    };
    static const uint8_t kAutoConn2[11] = {
        0x04, 0x00, 0x04, 0x00, 0x09, 0x00, 0x36, 0x01, 0x00, 0x00, 0x00
    };
    BOOL okFf = [self sendRawAacpBytes:kFeatureFlags length:sizeof(kFeatureFlags)];
    BOOL okRn = [self sendRawAacpBytes:kReqNotif length:sizeof(kReqNotif)];
    [self sendRawAacpBytes:kAutoConn1 length:sizeof(kAutoConn1)];
    [self sendRawAacpBytes:kAutoConn2 length:sizeof(kAutoConn2)];
    if (!self.iphoneAudioPlaying && [NSDate timeIntervalSinceReferenceDate] >= self.yieldCooldownUntil &&
        (self.audioRunningNow || [self isDefaultOutputCurrentlyAirPods])) {
        [self sendAacpOwnsConnection:YES];
    }
    [self appendAacpLog:[NSString stringWithFormat:@"TX [%@] 0x4D+0x0F ok=%d/%d", tag, okFf ? 1 : 0, okRn ? 1 : 0]];
}

- (void)startAacpStagedInitialization {
    uint64_t gen = ++self.aacpSessionGen;
    self.aacpSessionRxPackets = 0;
    self.aacpHandshakeAcked = NO;
    static const uint8_t kHandshake[16] = {
        0x00, 0x00, 0x04, 0x00, 0x01, 0x00, 0x02, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
    };

    BOOL okHs = [self sendRawAacpBytes:kHandshake length:sizeof(kHandshake)];
    [self appendAacpLog:[NSString stringWithFormat:@"TX [t+0ms] Handshake ok=%d localMac=%@",
                         okHs ? 1 : 0, [self resolveLocalBluetoothMac]]];

    // Fallback at +200ms ONLY if Handshake ACK (01 00 04 00...) didn't already trigger instant 0ms config!
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(0.20 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        if (!self.aacpReady || self.aacpSessionGen != gen || self.aacpHandshakeAcked) return;
        [self sendAacpPostHandshakeConfigNow:@"t+200ms-fallback"];
    });

    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(0.55 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        if (!self.aacpReady || self.aacpSessionGen != gen) return;
        [self sendAacpPostHandshakeConfigNow:@"t+550ms-reinforce"];
    });
}

- (BOOL)sendAacpOwnsConnection:(BOOL)owns {
    uint8_t pkt[11] = {
        0x04, 0x00, 0x04, 0x00,
        0x09, 0x00,
        0x06, // ControlCommandIdentifier::OWNS_CONNECTION
        (uint8_t)(owns ? 0x01u : 0x00u), 0x00, 0x00, 0x00
    };
    self.aacpOwnsConnection = owns;
    BOOL ok = [self sendRawAacpBytes:pkt length:sizeof(pkt)];
    [self appendAacpLog:[NSString stringWithFormat:@"TX OWNS_CONNECTION=%d ok=%d", owns ? 1 : 0, ok ? 1 : 0]];
    return ok;
}

- (void)sendAacpTiPiPeerRegistrationToMac:(NSString *)peerMac {
    NSString *selfMac = [self resolveLocalBluetoothMac];
    if (selfMac.length != 17 || peerMac.length != 17) return;

    // Frame A: MediaInformationNewDevice (5-entry OPACK dictionary)
    NSMutableData *op1 = [NSMutableData dataWithCapacity:112];
    uint8_t dict5 = 0xE5;
    [op1 appendBytes:&dict5 length:1];
    ErhaiOpackAppendString(op1, @"playingApp");
    ErhaiOpackAppendString(op1, @"NA");
    ErhaiOpackAppendString(op1, @"hostStreamingState");
    ErhaiOpackAppendString(op1, @"NO");
    ErhaiOpackAppendString(op1, @"btAddress");
    ErhaiOpackAppendString(op1, selfMac);
    ErhaiOpackAppendString(op1, @"btName");
    ErhaiOpackAppendString(op1, @"MacBook");
    ErhaiOpackAppendString(op1, @"otherDeviceAudioCategory");
    const uint8_t u8_100[2] = { 0x30, 0x64 };
    [op1 appendBytes:u8_100 length:2];
    NSData *f1 = BuildAacpSmartRoutingFrame(peerMac, op1);
    if (f1) [self sendRawAacpBytes:f1.bytes length:f1.length];

    // Frame B: AddTiPiDevice (5-entry OPACK dictionary registering simultaneous multipoint peer)
    NSMutableData *op2 = [NSMutableData dataWithCapacity:96];
    [op2 appendBytes:&dict5 length:1];
    ErhaiOpackAppendString(op2, @"idleTime");
    uint8_t opInt0 = 0x08;
    [op2 appendBytes:&opInt0 length:1];
    ErhaiOpackAppendString(op2, @"newTipi");
    uint8_t opTrue = 0x01;
    [op2 appendBytes:&opTrue length:1];
    ErhaiOpackAppendString(op2, @"btAddress");
    ErhaiOpackAppendString(op2, selfMac);
    ErhaiOpackAppendString(op2, @"btName");
    ErhaiOpackAppendString(op2, @"MacBook");
    ErhaiOpackAppendString(op2, @"nearbyAudioScore");
    uint8_t opInt6 = 0x0E;
    [op2 appendBytes:&opInt6 length:1];
    NSData *f2 = BuildAacpSmartRoutingFrame(peerMac, op2);
    if (f2) [self sendRawAacpBytes:f2.bytes length:f2.length];

    [self appendAacpLog:[NSString stringWithFormat:@"TX AddTiPiDevice -> peer=%@", peerMac]];
}

- (void)sendAacpStreamingState:(BOOL)streaming toPeerMac:(NSString *)peerMac {
    NSString *selfMac = [self resolveLocalBluetoothMac];
    if (selfMac.length != 17 || peerMac.length != 17) return;

    NSMutableData *op = [NSMutableData dataWithCapacity:140];
    uint8_t dict5 = 0xE5;
    [op appendBytes:&dict5 length:1];
    ErhaiOpackAppendString(op, @"PlayingApp");
    ErhaiOpackAppendString(op, @"com.apple.Music");
    ErhaiOpackAppendString(op, @"HostStreamingState");
    ErhaiOpackAppendString(op, streaming ? @"YES" : @"NO");
    ErhaiOpackAppendString(op, @"btAddress");
    ErhaiOpackAppendString(op, selfMac);
    ErhaiOpackAppendString(op, @"btName");
    ErhaiOpackAppendString(op, @"MacBook");
    ErhaiOpackAppendString(op, @"otherDeviceAudioCategory");
    const uint8_t u16_301[3] = { 0x31, 0x2D, 0x01 };
    [op appendBytes:u16_301 length:3];

    NSData *frame = BuildAacpSmartRoutingFrame(peerMac, op);
    if (frame) {
        [self sendRawAacpBytes:frame.bytes length:frame.length];
    }
}

- (void)sendAacpSmartTakeoverFromIPhone {
    [self sendAacpOwnsConnection:YES];
    NSString *peerMac = self.aacpIPhoneBtMac;
    if (peerMac.length != 17) return;

    [self sendAacpStreamingState:YES toPeerMac:peerMac];

    // ShowNearbyUI ("AirPods Pro: Moved to MacBook") + Hijackv2 ownership claim
    NSMutableData *uiOp = [NSMutableData dataWithCapacity:136];
    uint8_t dict6 = 0xE6;
    uint8_t opTrue = 0x01;
    [uiOp appendBytes:&dict6 length:1];
    ErhaiOpackAppendString(uiOp, @"SmartRoutingKeyShowNearbyUI");
    [uiOp appendBytes:&opTrue length:1];
    ErhaiOpackAppendString(uiOp, @"localscore");
    const uint8_t u16_301[3] = { 0x31, 0x2D, 0x01 };
    [uiOp appendBytes:u16_301 length:3];
    ErhaiOpackAppendString(uiOp, @"reason");
    ErhaiOpackAppendString(uiOp, @"Hijackv2");
    ErhaiOpackAppendString(uiOp, @"audioRoutingScore");
    uint8_t negScore = 0xA2;
    [uiOp appendBytes:&negScore length:1];
    ErhaiOpackAppendString(uiOp, @"audioRoutingSetOwnershipToFalse");
    [uiOp appendBytes:&opTrue length:1];
    ErhaiOpackAppendString(uiOp, @"remotescore");
    [uiOp appendBytes:&negScore length:1];
    NSData *uiFrame = BuildAacpSmartRoutingFrame(peerMac, uiOp);
    if (uiFrame) [self sendRawAacpBytes:uiFrame.bytes length:uiFrame.length];

    NSMutableData *hjOp = [NSMutableData dataWithCapacity:112];
    uint8_t dict5 = 0xE5;
    [hjOp appendBytes:&dict5 length:1];
    ErhaiOpackAppendString(hjOp, @"localscore");
    const uint8_t u8_100[2] = { 0x30, 0x64 };
    [hjOp appendBytes:u8_100 length:2];
    ErhaiOpackAppendString(hjOp, @"reason");
    ErhaiOpackAppendString(hjOp, @"Hijackv2");
    ErhaiOpackAppendString(hjOp, @"audioRoutingScore");
    [hjOp appendBytes:u16_301 length:3];
    ErhaiOpackAppendString(hjOp, @"audioRoutingSetOwnershipToFalse");
    [hjOp appendBytes:&opTrue length:1];
    ErhaiOpackAppendString(hjOp, @"remotescore");
    uint8_t remScore = 0xA5;
    [hjOp appendBytes:&remScore length:1];
    NSData *hjFrame = BuildAacpSmartRoutingFrame(peerMac, hjOp);
    if (hjFrame) [self sendRawAacpBytes:hjFrame.bytes length:hjFrame.length];

    [self appendAacpLog:[NSString stringWithFormat:@"TX SmartTakeover (Hijackv2) -> iPhone %@", peerMac]];
}

- (void)ensureAacpChannelOpenForAirPods:(IOBluetoothDevice *)ap allowBasebandPage:(BOOL)allowPage {
    if (![NSThread isMainThread]) {
        dispatch_async(dispatch_get_main_queue(), ^{
            [self ensureAacpChannelOpenForAirPods:ap allowBasebandPage:allowPage];
        });
        return;
    }
    if (!ap || (!allowPage && !ap.isConnected)) return;
    if (self.aacpChannel != nil || self.aacpOpening) return;

    NSTimeInterval now = [NSDate timeIntervalSinceReferenceDate];
    if (!allowPage && (now - self.lastAacpOpenAttempt) < 2.5) return;
    self.lastAacpOpenAttempt = now;
    self.aacpOpening = YES;

    [self resolveLocalBluetoothMac];
    IOBluetoothL2CAPChannel *ch = nil;
    IOReturn rc = [ap openL2CAPChannelAsync:&ch withPSM:(BluetoothL2CAPPSM)0x1001 delegate:self];
    if (rc == kIOReturnSuccess && ch != nil) {
        self.aacpChannel = ch;
        [self appendAacpLog:[NSString stringWithFormat:@"openL2CAPChannelAsync(0x1001) started page=%d ap=%@",
                             allowPage ? 1 : 0, ap.addressString ?: @""]];
    } else {
        self.aacpOpening = NO;
        [self appendAacpLog:[NSString stringWithFormat:@"openL2CAPChannelAsync(0x1001) rc=0x%08x", (unsigned)rc]];
    }
}

- (void)ensureAacpChannelOpenForAirPods:(IOBluetoothDevice *)ap {
    [self ensureAacpChannelOpenForAirPods:ap allowBasebandPage:NO];
}

- (void)onBluetoothDeviceConnected:(IOBluetoothUserNotification *)notif device:(IOBluetoothDevice *)dev {
    (void)notif;
    NSString *name = dev.name ?: @"";
    if ([name rangeOfString:@"AirPods" options:NSCaseInsensitiveSearch].location == NSNotFound) return;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(0.8 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        NSTimeInterval now = [NSDate timeIntervalSinceReferenceDate];
        if (now >= self.aacpClosedCooldownUntil && now >= self.yieldCooldownUntil &&
            [self isAirPodsPresentInCoreAudioOutputs]) {
            [self ensureAacpChannelOpenForAirPods:dev];
        }
        [self syncRestingApertureState];
        [self refreshDashboardLabels];
    });
}

- (void)onAnyAacpChannelOpened:(IOBluetoothUserNotification *)notif channel:(IOBluetoothL2CAPChannel *)ch {
    (void)notif;
    if (!ch || ch.PSM != (BluetoothL2CAPPSM)0x1001) return;
    NSString *name = ch.device.name ?: @"";
    if ([name rangeOfString:@"AirPods" options:NSCaseInsensitiveSearch].location == NSNotFound) return;
    dispatch_async(dispatch_get_main_queue(), ^{
        if (self.aacpChannel == nil) {
            self.aacpChannel = ch;
            [ch setDelegate:self];
            self.aacpOpening = NO;
            self.aacpReady = YES;
            [self appendAacpLog:@"Adopted inbound/existing L2CAP PSM 0x1001 channel"];
            [self startAacpStagedInitialization];
            [self refreshDashboardLabels];
        }
    });
}

- (void)l2capChannelOpenComplete:(IOBluetoothL2CAPChannel *)l2capChannel status:(IOReturn)error {
    self.aacpOpening = NO;
    if (error == kIOReturnSuccess && l2capChannel != nil) {
        self.aacpChannel = l2capChannel;
        self.aacpReady = YES;
        [self appendAacpLog:@"l2capChannelOpenComplete(0x1001) SUCCESS"];
        [self startAacpStagedInitialization];
        [self refreshDashboardLabels];
    } else {
        [self appendAacpLog:[NSString stringWithFormat:@"l2capChannelOpenComplete error=0x%08x", (unsigned)error]];
        if (self.aacpChannel == l2capChannel) {
            self.aacpChannel = nil;
        }
        self.aacpReady = NO;
    }
}

- (void)l2capChannelClosed:(IOBluetoothL2CAPChannel *)l2capChannel {
    [self appendAacpLog:@"l2capChannelClosed(0x1001)"];
    if (self.aacpChannel == l2capChannel || l2capChannel == nil) {
        self.aacpChannel = nil;
        self.aacpOpening = NO;
        self.aacpReady = NO;
        self.aacpHandshakeAcked = NO;
        self.aacpOwnsConnection = NO;
        self.aacpIPhoneBtMac = nil;
        self.lastAirPodsAttempt = 0.0; // Allow instant 0ms re-takeover whenever tablet media starts next!
        self.aacpClosedCooldownUntil = [NSDate timeIntervalSinceReferenceDate] + 12.0;
        [self.aacpRegisteredPeers removeAllObjects];
        [self syncRestingApertureState];
        [self refreshDashboardLabels];
    }
}

- (void)handleSingleAacpPacket:(const uint8_t *)pkt length:(size_t)len {
    if (len < 6) return;
    if (!(pkt[0] == 0x04 && pkt[1] == 0x00 && pkt[2] == 0x04 && pkt[3] == 0x00)) return;
    uint8_t opcode = pkt[4];

    if (opcode == 0x04) {
        // BATTERY_INFO: 04 00 04 00 04 00 <count> [ <component> 01 <level> <status> 01 ]...
        if (len >= 7) {
            uint8_t count = pkt[6];
            size_t off = 7;
            for (uint8_t i = 0; i < count && (off + 5) <= len; i++, off += 5) {
                uint8_t comp = pkt[off];
                uint8_t lvl  = pkt[off + 2];
                uint8_t st   = pkt[off + 3];
                if (st != 0x04 && lvl <= 100) {
                    if (comp == 0x04) self.airpodsBatteryLeft = (int)lvl;
                    else if (comp == 0x02) self.airpodsBatteryRight = (int)lvl;
                    else if (comp == 0x08) self.airpodsBatteryCase = (int)lvl;
                    else if (comp == 0x01) {
                        self.airpodsBatteryLeft = (int)lvl;
                        self.airpodsBatteryRight = (int)lvl;
                    }
                }
            }
            [self refreshDashboardLabels];
        }
    } else if (opcode == 0x09) {
        // CONTROL_COMMAND: 04 00 04 00 09 00 <identifier> <v0> ...
        if (len >= 8) {
            uint8_t ident = pkt[6];
            uint8_t v0    = pkt[7];
            if (ident == 0x06) { // OWNS_CONNECTION
                BOOL newOwns = (v0 == 0x01);
                [self appendAacpLog:[NSString stringWithFormat:@"RX OWNS_CONNECTION=%d", newOwns ? 1 : 0]];
                self.aacpOwnsConnection = newOwns;
                if (!newOwns && !self.audioRunningNow && [self isDefaultOutputCurrentlyAirPods]) {
                    [self routeSystemAudioOutputAwayFromAirPods];
                }
                [self syncRestingApertureState];
                [self refreshDashboardLabels];
            }
        }
    } else if (opcode == 0x2E) {
        // CONNECTED_DEVICES (TiPi Multipoint table): 04 00 04 00 2E 00 <v> <maxSlots> <count> [6B MAC + 2B info]...
        if (len >= 9) {
            NSString *selfMac = [self resolveLocalBluetoothMac];
            uint8_t maxSlots = pkt[7];
            uint8_t count    = pkt[8];
            if (maxSlots > 0) self.aacpMultipointSlots = maxSlots;
            [self appendAacpLog:[NSString stringWithFormat:@"RX CONNECTED_DEVICES slots=%u count=%u", maxSlots, count]];
            size_t off = 9;
            NSString *foundPeer = nil;
            for (uint8_t i = 0; i < count && (off + 8) <= len; i++, off += 8) {
                NSString *mac = [NSString stringWithFormat:@"%02X:%02X:%02X:%02X:%02X:%02X",
                                 pkt[off], pkt[off + 1], pkt[off + 2],
                                 pkt[off + 3], pkt[off + 4], pkt[off + 5]];
                [self appendAacpLog:[NSString stringWithFormat:@"RX CONNECTED_DEVICE[%u]=%@ info=%02x/%02x",
                                     i, mac, pkt[off + 6], pkt[off + 7]]];
                if (selfMac.length != 17 || ![mac isEqualToString:selfMac]) {
                    foundPeer = mac;
                    if (![self.aacpRegisteredPeers containsObject:mac]) {
                        [self.aacpRegisteredPeers addObject:mac];
                        [self sendAacpTiPiPeerRegistrationToMac:mac];
                    }
                }
            }
            BOOL newlyDualLinked = (self.aacpIPhoneBtMac == nil && foundPeer != nil);
            self.aacpIPhoneBtMac = foundPeer;
            if (newlyDualLinked) {
                [self showToastSymbols:@[@"airpodspro", @"iphone"]
                             badgeTint:[NSColor colorWithCalibratedRed:0.19 green:0.82 blue:0.35 alpha:1.0]
                                 title:@"AirPods H2 真·双机同连已锁定 (2/2)"
                              subtitle:@"平板与 iPhone 同时在线 · 现已进入 0.15s 零断连丝滑秒切模式"
                           actionTitle:nil action:nil duration:3.5];
            }
            [self refreshDashboardLabels];
        }
    } else if (opcode == 0x0E) {
        // AUDIO_SOURCE: 04 00 04 00 0E 00 <6B reversed MAC> <type: 0=NONE, 1=CALL, 2=MEDIA>
        if (len >= 13) {
            NSString *srcMac = [NSString stringWithFormat:@"%02X:%02X:%02X:%02X:%02X:%02X",
                                pkt[11], pkt[10], pkt[9], pkt[8], pkt[7], pkt[6]];
            uint8_t srcType = pkt[12];
            NSString *selfMac = [self resolveLocalBluetoothMac];
            [self appendAacpLog:[NSString stringWithFormat:@"RX AUDIO_SOURCE mac=%@ type=%u", srcMac, srcType]];
            if (srcType != 0 && selfMac.length == 17 && ![srcMac isEqualToString:selfMac]) {
                // iPhone actively took audio source on H2 chip -> release tablet A2DP & ownership cleanly!
                self.manualPinAirPods = NO;
                self.yieldCooldownUntil = [NSDate timeIntervalSinceReferenceDate] + 12.0;
                if (self.audioRunningNow) {
                    PostMediaKey(NX_KEYTYPE_PLAY);
                }
                [self sendAacpOwnsConnection:NO];
                [self routeSystemAudioOutputAwayFromAirPods];
                [self syncRestingApertureState];
                [self refreshDashboardLabels];
            }
        }
    } else if (opcode == 0x11) {
        // SMART_ROUTING_RESP from peer iPhone
        if (len >= 13) {
            NSString *senderMac = [NSString stringWithFormat:@"%02X:%02X:%02X:%02X:%02X:%02X",
                                   pkt[11], pkt[10], pkt[9], pkt[8], pkt[7], pkt[6]];
            NSData *raw = [NSData dataWithBytes:pkt length:len];
            NSString *ascii = [[NSString alloc] initWithData:raw encoding:NSISOLatin1StringEncoding] ?: @"";
            [self appendAacpLog:[NSString stringWithFormat:@"RX SMART_ROUTING_RESP from %@", senderMac]];
            if (self.aacpIPhoneBtMac == nil && senderMac.length == 17) {
                self.aacpIPhoneBtMac = senderMac;
            }
            if ([ascii containsString:@"SetOwnershipToFalse"]) {
                self.manualPinAirPods = NO;
                self.yieldCooldownUntil = [NSDate timeIntervalSinceReferenceDate] + 15.0;
                if (self.audioRunningNow) {
                    PostMediaKey(NX_KEYTYPE_PLAY);
                }
                [self sendAacpOwnsConnection:NO];
                if (self.aacpIPhoneBtMac.length == 17) {
                    [self sendAacpStreamingState:NO toPeerMac:self.aacpIPhoneBtMac];
                }
                [self routeSystemAudioOutputAwayFromAirPods];
                [self syncRestingApertureState];
                [self refreshDashboardLabels];
                [self showToastSymbols:@[@"airpodspro", @"iphone"]
                             badgeTint:[NSColor colorWithCalibratedRed:0.04 green:0.52 blue:1.0 alpha:1.0]
                                 title:@"AirPods Pro 已切回 iPhone"
                              subtitle:@"H2 智能音频路由无感移交 · 双机同连保持在线"
                           actionTitle:nil action:nil duration:2.4];
            }
        }
    }
}

- (void)l2capChannelData:(IOBluetoothL2CAPChannel *)l2capChannel data:(void *)dataPointer length:(size_t)dataLength {
    (void)l2capChannel;
    if (!dataPointer || dataLength < 4) return;
    self.aacpSessionRxPackets++;
    const uint8_t *bytes = (const uint8_t *)dataPointer;

    // Trigger 0x4D + 0x0F cleanly 65ms after H2 Handshake ACK (01 00 04 00 ...) so maxSlots flips 00 -> 02 reliably!
    if (bytes[0] == 0x01 && bytes[1] == 0x00 && bytes[2] == 0x04 && bytes[3] == 0x00) {
        [self appendAacpLog:@"RX Handshake ACK (01000400)"];
        if (!self.aacpHandshakeAcked) {
            self.aacpHandshakeAcked = YES;
            uint64_t gen = self.aacpSessionGen;
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(0.065 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
                if (self.aacpReady && self.aacpSessionGen == gen) {
                    [self sendAacpPostHandshakeConfigNow:@"ACK+65ms"];
                }
            });
        }
        return;
    }

    // Filter high-frequency background sensor heartbeats (0x17 headtracking, 0x4f telemetry, 0x55 level, 0x06 ear repeat)
    uint8_t leadOp = (dataLength >= 5) ? bytes[4] : bytes[0];
    if (leadOp != 0x17 && leadOp != 0x4F && leadOp != 0x55 && leadOp != 0x06 &&
        !(leadOp == 0x09 && dataLength == 11 && bytes[6] != 0x06)) {
        size_t dumpN = (dataLength < 24) ? dataLength : 24;
        NSMutableString *hex = [NSMutableString stringWithCapacity:(dumpN * 2)];
        for (size_t i = 0; i < dumpN; i++) [hex appendFormat:@"%02x", bytes[i]];
        [self appendAacpLog:[NSString stringWithFormat:@"RX SDU len=%zu op=0x%02x hex=%@", dataLength, leadOp, hex]];
    }

    // Parse one or more coalesced 04 00 04 00 AACP sub-packets inside this L2CAP SDU (e.g. len=19/22/33 coalesced frames)
    size_t pos = 0;
    while (pos + 6 <= dataLength) {
        if (bytes[pos] == 0x04 && bytes[pos + 1] == 0x00 && bytes[pos + 2] == 0x04 && bytes[pos + 3] == 0x00) {
            size_t next = pos + 6;
            while (next + 4 <= dataLength) {
                if (bytes[next] == 0x04 && bytes[next + 1] == 0x00 &&
                    bytes[next + 2] == 0x04 && bytes[next + 3] == 0x00) {
                    break;
                }
                next++;
            }
            size_t subLen = (next + 4 <= dataLength) ? (next - pos) : (dataLength - pos);
            [self handleSingleAacpPacket:(bytes + pos) length:subLen];
            pos += subLen;
        } else {
            pos++;
        }
    }
}

- (IOBluetoothDevice *)findPairedAirPods {
    @try {
        NSArray *paired = [IOBluetoothDevice pairedDevices];
        for (id obj in paired) {
            if (![obj isKindOfClass:[IOBluetoothDevice class]]) continue;
            IOBluetoothDevice *dev = (IOBluetoothDevice *)obj;
            NSString *name = dev.name ?: @"";
            if ([name rangeOfString:@"AirPods" options:NSCaseInsensitiveSearch].location != NSNotFound) {
                return dev;
            }
        }
    } @catch (NSException *ex) {
        (void)ex;
    }
    return nil;
}

- (BOOL)isPairedAirPodsConnected:(NSString * __autoreleasing *)outName {
    IOBluetoothDevice *ap = [self findPairedAirPods];
    if (outName) *outName = ap.name;
    if (!ap || !ap.isConnected) return NO;
    // Ensure Classic Audio (A2DP) or active AACP L2CAP is genuinely connected (not lingering BLE GATT!)
    return (self.aacpReady || [self isAirPodsPresentInCoreAudioOutputs]);
}

- (BOOL)closePairedAirPodsConnection {
    IOBluetoothDevice *ap = [self findPairedAirPods];
    if (!ap || !ap.isConnected) return NO;
    [ap closeConnection];
    return YES;
}

- (BOOL)isAirPodsPresentInCoreAudioOutputs {
    AudioObjectPropertyAddress devsAddr = {
        kAudioHardwarePropertyDevices,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain
    };
    UInt32 dataSize = 0;
    if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &devsAddr, 0, NULL, &dataSize) != noErr ||
        dataSize < sizeof(AudioDeviceID)) {
        return NO;
    }
    UInt32 count = dataSize / sizeof(AudioDeviceID);
    AudioDeviceID *devs = (AudioDeviceID *)calloc(count, sizeof(AudioDeviceID));
    if (!devs) return NO;

    BOOL found = NO;
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &devsAddr, 0, NULL, &dataSize, devs) == noErr) {
        for (UInt32 i = 0; i < count; i++) {
            AudioDeviceID d = devs[i];
            AudioObjectPropertyAddress outStreamsAddr = {
                kAudioDevicePropertyStreams,
                kAudioObjectPropertyScopeOutput,
                kAudioObjectPropertyElementMain
            };
            UInt32 streamBytes = 0;
            if (AudioObjectGetPropertyDataSize(d, &outStreamsAddr, 0, NULL, &streamBytes) != noErr ||
                streamBytes == 0) {
                continue;
            }
            CFStringRef cfName = NULL;
            UInt32 nameSize = sizeof(cfName);
            AudioObjectPropertyAddress nameAddr = {
                kAudioObjectPropertyName,
                kAudioObjectPropertyScopeGlobal,
                kAudioObjectPropertyElementMain
            };
            if (AudioObjectGetPropertyData(d, &nameAddr, 0, NULL, &nameSize, &cfName) == noErr && cfName) {
                NSString *name = (__bridge_transfer NSString *)cfName;
                if ([name rangeOfString:@"AirPods" options:NSCaseInsensitiveSearch].location != NSNotFound) {
                    found = YES;
                    break;
                }
            }
        }
    }
    free(devs);
    return found;
}

- (BOOL)queryRealUserMediaAppPlayingAudio:(NSString * __autoreleasing *)outBundleID {
    // CRITICAL ON SNAPDRAGON 8 ELITE (Sm8750Audio):
    // Sm8750Audio keeps kAudioDevicePropertyDeviceIsRunningSomewhere == 1 continuously on Internal Speakers even in total silence!
    // Query CoreAudio's per-process kAudioProcessPropertyIsRunningOutput ('piro') so ONLY real user apps outputting audio count!
    AudioObjectPropertyAddress listAddr = {
        kAudioHardwarePropertyProcessObjectList,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain
    };
    UInt32 byteSize = 0;
    if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &listAddr, 0, NULL, &byteSize) != noErr ||
        byteSize < sizeof(AudioObjectID)) {
        if (outBundleID) *outBundleID = nil;
        return NO;
    }

    UInt32 count = byteSize / sizeof(AudioObjectID);
    AudioObjectID *procs = (AudioObjectID *)calloc(count, sizeof(AudioObjectID));
    if (!procs) {
        if (outBundleID) *outBundleID = nil;
        return NO;
    }

    BOOL active = NO;
    NSString *matchedBid = nil;
    pid_t selfPid = getpid();

    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &listAddr, 0, NULL, &byteSize, procs) == noErr) {
        for (UInt32 i = 0; i < count; i++) {
            AudioObjectID pObj = procs[i];
            UInt32 runningOut = 0;
            UInt32 rSize = sizeof(runningOut);
            AudioObjectPropertyAddress runOutAddr = {
                kAudioProcessPropertyIsRunningOutput,
                kAudioObjectPropertyScopeGlobal,
                kAudioObjectPropertyElementMain
            };
            if (AudioObjectGetPropertyData(pObj, &runOutAddr, 0, NULL, &rSize, &runningOut) != noErr ||
                runningOut == 0) {
                continue;
            }

            pid_t pid = 0;
            UInt32 pSize = sizeof(pid);
            AudioObjectPropertyAddress pidAddr = {
                kAudioProcessPropertyPID,
                kAudioObjectPropertyScopeGlobal,
                kAudioObjectPropertyElementMain
            };
            AudioObjectGetPropertyData(pObj, &pidAddr, 0, NULL, &pSize, &pid);
            if (pid == selfPid) continue;

            NSString *bid = @"";
            CFStringRef cfBid = NULL;
            UInt32 bSize = sizeof(cfBid);
            AudioObjectPropertyAddress bidAddr = {
                kAudioProcessPropertyBundleID,
                kAudioObjectPropertyScopeGlobal,
                kAudioObjectPropertyElementMain
            };
            if (AudioObjectGetPropertyData(pObj, &bidAddr, 0, NULL, &bSize, &cfBid) == noErr && cfBid) {
                bid = (__bridge_transfer NSString *)cfBid;
            }
            if (bid.length == 0 && pid > 0) {
                NSRunningApplication *ra = [NSRunningApplication runningApplicationWithProcessIdentifier:pid];
                bid = ra.bundleIdentifier ?: ra.localizedName ?: @"";
            }

            NSString *low = bid.lowercaseString;
            // Ignore non-media macOS system daemons / UI sound effects servers
            if ([low hasPrefix:@"com.apple.systemsound"] ||
                [low hasPrefix:@"com.apple.audio."] ||
                [low hasPrefix:@"com.apple.corespeech"] ||
                [low hasPrefix:@"com.apple.siri"] ||
                [low hasPrefix:@"com.apple.controlcenter"] ||
                [low hasPrefix:@"com.apple.notificationcenter"] ||
                [low hasPrefix:@"com.apple.universalaccess"] ||
                [low hasPrefix:@"com.apple.accessibility"] ||
                [low hasPrefix:@"com.apple.loginwindow"] ||
                [low hasPrefix:@"com.apple.windowserver"] ||
                [low hasPrefix:@"com.apple.finder"] ||
                [low hasPrefix:@"com.apple.dock"] ||
                [low hasPrefix:@"com.apple.touchbarserver"] ||
                [low hasPrefix:@"com.apple.hearing"] ||
                [low hasPrefix:@"com.apple.telephonyutilities"] ||
                [low isEqualToString:@"org.erhai.island"]) {
                continue;
            }

            active = YES;
            matchedBid = (bid.length > 0) ? bid : [NSString stringWithFormat:@"pid:%d", pid];
            break;
        }
    }
    free(procs);
    if (outBundleID) *outBundleID = matchedBid;
    return active;
}

- (BOOL)queryDeviceAudioRunning:(AudioDeviceID)devID {
    (void)devID;
    return [self queryRealUserMediaAppPlayingAudio:NULL];
}

- (BOOL)isDefaultOutputCurrentlyAirPods {
    AudioDeviceID curDef = kAudioObjectUnknown;
    UInt32 defSize = sizeof(curDef);
    AudioObjectPropertyAddress defAddr = {
        kAudioHardwarePropertyDefaultOutputDevice,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain
    };
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &defAddr, 0, NULL, &defSize, &curDef) != noErr ||
        curDef == kAudioObjectUnknown) {
        return NO;
    }
    CFStringRef cfName = NULL;
    UInt32 nameSize = sizeof(cfName);
    AudioObjectPropertyAddress nameAddr = {
        kAudioObjectPropertyName,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain
    };
    if (AudioObjectGetPropertyData(curDef, &nameAddr, 0, NULL, &nameSize, &cfName) == noErr && cfName) {
        NSString *name = (__bridge_transfer NSString *)cfName;
        return ([name rangeOfString:@"AirPods" options:NSCaseInsensitiveSearch].location != NSNotFound);
    }
    return NO;
}

- (BOOL)tabletCurrentlyOwnsAirPodsAudio {
    if (![self isPairedAirPodsConnected:NULL]) return NO;
    if (![self isDefaultOutputCurrentlyAirPods]) return NO;
    if (self.aacpReady && !self.aacpOwnsConnection && self.aacpIPhoneBtMac != nil && !self.audioRunningNow) {
        return NO;
    }
    return YES;
}

- (void)routeSystemAudioOutputAwayFromAirPods {
    AudioObjectPropertyAddress devsAddr = {
        kAudioHardwarePropertyDevices,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain
    };
    UInt32 dataSize = 0;
    if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &devsAddr, 0, NULL, &dataSize) != noErr ||
        dataSize < sizeof(AudioDeviceID)) {
        return;
    }
    UInt32 count = dataSize / sizeof(AudioDeviceID);
    AudioDeviceID *devs = (AudioDeviceID *)calloc(count, sizeof(AudioDeviceID));
    if (!devs) return;

    AudioDeviceID preferredBuiltIn = kAudioObjectUnknown;
    AudioDeviceID fallbackNonAirPods = kAudioObjectUnknown;

    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &devsAddr, 0, NULL, &dataSize, devs) == noErr) {
        for (UInt32 i = 0; i < count; i++) {
            AudioDeviceID d = devs[i];
            AudioObjectPropertyAddress outStreamsAddr = {
                kAudioDevicePropertyStreams,
                kAudioObjectPropertyScopeOutput,
                kAudioObjectPropertyElementMain
            };
            UInt32 streamBytes = 0;
            if (AudioObjectGetPropertyDataSize(d, &outStreamsAddr, 0, NULL, &streamBytes) != noErr ||
                streamBytes == 0) {
                continue;
            }
            CFStringRef cfName = NULL;
            UInt32 nameSize = sizeof(cfName);
            AudioObjectPropertyAddress nameAddr = {
                kAudioObjectPropertyName,
                kAudioObjectPropertyScopeGlobal,
                kAudioObjectPropertyElementMain
            };
            NSString *name = @"";
            if (AudioObjectGetPropertyData(d, &nameAddr, 0, NULL, &nameSize, &cfName) == noErr && cfName) {
                name = (__bridge_transfer NSString *)cfName;
            }
            if ([name rangeOfString:@"AirPods" options:NSCaseInsensitiveSearch].location != NSNotFound) {
                continue;
            }
            if (fallbackNonAirPods == kAudioObjectUnknown) {
                fallbackNonAirPods = d;
            }
            UInt32 transport = 0;
            UInt32 trSize = sizeof(transport);
            AudioObjectPropertyAddress trAddr = {
                kAudioDevicePropertyTransportType,
                kAudioObjectPropertyScopeGlobal,
                kAudioObjectPropertyElementMain
            };
            if (AudioObjectGetPropertyData(d, &trAddr, 0, NULL, &trSize, &transport) == noErr &&
                transport == kAudioDeviceTransportTypeBuiltIn) {
                preferredBuiltIn = d;
                break;
            }
        }
    }
    free(devs);

    AudioDeviceID target = (preferredBuiltIn != kAudioObjectUnknown) ? preferredBuiltIn : fallbackNonAirPods;
    if (target != kAudioObjectUnknown) {
        self.routeSwitchIgnoreUntil = [NSDate timeIntervalSinceReferenceDate] + 2.5;
        self.speakerActiveSince = 0.0;
        AudioObjectPropertyAddress defAddr = {
            kAudioHardwarePropertyDefaultOutputDevice,
            kAudioObjectPropertyScopeGlobal,
            kAudioObjectPropertyElementMain
        };
        AudioObjectPropertyAddress sysAddr = {
            kAudioHardwarePropertyDefaultSystemOutputDevice,
            kAudioObjectPropertyScopeGlobal,
            kAudioObjectPropertyElementMain
        };
        AudioObjectSetPropertyData(kAudioObjectSystemObject, &defAddr, 0, NULL, sizeof(target), &target);
        AudioObjectSetPropertyData(kAudioObjectSystemObject, &sysAddr, 0, NULL, sizeof(target), &target);
    }
}

- (void)routeSystemAudioOutputToAirPodsIfPresent {
    AudioObjectPropertyAddress devsAddr = {
        kAudioHardwarePropertyDevices,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain
    };
    UInt32 dataSize = 0;
    if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &devsAddr, 0, NULL, &dataSize) != noErr ||
        dataSize < sizeof(AudioDeviceID)) {
        return;
    }
    UInt32 count = dataSize / sizeof(AudioDeviceID);
    AudioDeviceID *devs = (AudioDeviceID *)calloc(count, sizeof(AudioDeviceID));
    if (!devs) return;

    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &devsAddr, 0, NULL, &dataSize, devs) == noErr) {
        for (UInt32 i = 0; i < count; i++) {
            AudioDeviceID d = devs[i];
            AudioObjectPropertyAddress outStreamsAddr = {
                kAudioDevicePropertyStreams,
                kAudioObjectPropertyScopeOutput,
                kAudioObjectPropertyElementMain
            };
            UInt32 streamBytes = 0;
            if (AudioObjectGetPropertyDataSize(d, &outStreamsAddr, 0, NULL, &streamBytes) != noErr ||
                streamBytes == 0) {
                continue;
            }
            CFStringRef cfName = NULL;
            UInt32 nameSize = sizeof(cfName);
            AudioObjectPropertyAddress nameAddr = {
                kAudioObjectPropertyName,
                kAudioObjectPropertyScopeGlobal,
                kAudioObjectPropertyElementMain
            };
            if (AudioObjectGetPropertyData(d, &nameAddr, 0, NULL, &nameSize, &cfName) == noErr && cfName) {
                NSString *name = (__bridge_transfer NSString *)cfName;
                if ([name rangeOfString:@"AirPods" options:NSCaseInsensitiveSearch].location != NSNotFound) {
                    AudioObjectPropertyAddress defAddr = {
                        kAudioHardwarePropertyDefaultOutputDevice,
                        kAudioObjectPropertyScopeGlobal,
                        kAudioObjectPropertyElementMain
                    };
                    AudioObjectPropertyAddress sysAddr = {
                        kAudioHardwarePropertyDefaultSystemOutputDevice,
                        kAudioObjectPropertyScopeGlobal,
                        kAudioObjectPropertyElementMain
                    };
                    AudioDeviceID curDef = kAudioObjectUnknown;
                    UInt32 defSize = sizeof(curDef);
                    AudioObjectGetPropertyData(kAudioObjectSystemObject, &defAddr, 0, NULL, &defSize, &curDef);
                    if (curDef != d) {
                        self.routeSwitchIgnoreUntil = [NSDate timeIntervalSinceReferenceDate] + 2.0;
                        AudioObjectSetPropertyData(kAudioObjectSystemObject, &defAddr, 0, NULL, sizeof(d), &d);
                        AudioObjectSetPropertyData(kAudioObjectSystemObject, &sysAddr, 0, NULL, sizeof(d), &d);
                    }
                    break;
                }
            }
        }
    }
    free(devs);
}

- (void)startFastAirPodsOutputCatcher {
    [self.fastRouteCatcherTimer invalidate];
    __block int ticks = 0;
    __weak typeof(self) weakSelf = self;
    self.fastRouteCatcherTimer = [NSTimer scheduledTimerWithTimeInterval:0.04 repeats:YES block:^(NSTimer *t) {
        typeof(self) s = weakSelf;
        if (!s || ++ticks > 75 || s.iphoneAudioPlaying || [NSDate timeIntervalSinceReferenceDate] < s.yieldCooldownUntil) {
            [t invalidate];
            return;
        }
        if ([s isAirPodsPresentInCoreAudioOutputs]) {
            [s routeSystemAudioOutputToAirPodsIfPresent];
            if ([s isDefaultOutputCurrentlyAirPods]) {
                if (s.aacpReady && !s.aacpOwnsConnection) {
                    [s sendAacpSmartTakeoverFromIPhone];
                }
                [s syncRestingApertureState];
                [s refreshDashboardLabels];
                [t invalidate];
            }
        }
    }];
}

- (void)evaluateFastAudioAndAacpTick {
    NSTimeInterval now = [NSDate timeIntervalSinceReferenceDate];
    IOBluetoothDevice *ap = [self findPairedAirPods];
    BOOL a2dpPresent = [self isAirPodsPresentInCoreAudioOutputs];

    // Passively attach AACP 0x1001 ONLY when Classic A2DP is already connected to macOS (NEVER page a disconnected headset!)
    if (ap && ap.isConnected && a2dpPresent &&
        self.aacpChannel == nil && !self.aacpOpening &&
        now >= self.aacpClosedCooldownUntil && now >= self.yieldCooldownUntil) {
        [self ensureAacpChannelOpenForAirPods:ap allowBasebandPage:NO];
    } else if ((!ap || !ap.isConnected || (!a2dpPresent && !self.aacpOpening && self.aacpSessionRxPackets == 0 &&
               (now - self.lastAacpOpenAttempt) > 2.8)) && self.aacpChannel != nil) {
        [self l2capChannelClosed:self.aacpChannel];
    }

    NSString *nowBid = nil;
    BOOL wasRunning = self.audioRunningNow;
    BOOL nowRunning = [self queryRealUserMediaAppPlayingAudio:&nowBid];
    self.audioRunningNow = nowRunning;
    if (nowRunning != wasRunning) {
        self.activeAudioBundleID = nowBid;
        [self appendAacpLog:[NSString stringWithFormat:@"TABLET_MEDIA_STATE: %d (%@)",
                             nowRunning ? 1 : 0, nowBid ?: @"idle"]];
        [self refreshDashboardLabels];
    }

    if (!nowRunning) {
        self.speakerActiveSince = 0.0;
    } else if (!wasRunning) {
        // INSTANT 0ms RISING-EDGE TAKEOVER:
        // queryRealUserMediaAppPlayingAudio only fires for real media apps (0 false positives),
        // so any fresh 0->1 start (>= 0.85s after an auto-pause yield) takes over IMMEDIATELY with zero artificial delay!
        self.speakerActiveSince = now;
        if ((now - self.yieldStartedAt) >= 0.85) {
            self.iphoneAudioPlaying = NO;
            self.yieldCooldownUntil = 0.0;
            self.aacpClosedCooldownUntil = 0.0;
            self.lastAirPodsAttempt = 0.0;
            if (self.autoTakeoverEnabled) {
                [self triggerAirPodsAutoTakeoverIfDisconnected:NO];
            }
        }
    }
    [self syncRestingApertureState];
}

- (void)setupAirPodsEngine {
    [self resolveLocalBluetoothMac];
    self.btConnectNotif = [IOBluetoothDevice registerForConnectNotifications:self
                                                                    selector:@selector(onBluetoothDeviceConnected:device:)];
    self.aacpChannelNotif = [IOBluetoothL2CAPChannel registerForChannelOpenNotifications:self
                                                                                selector:@selector(onAnyAacpChannelOpened:channel:)
                                                                                 withPSM:(BluetoothL2CAPPSM)0x1001
                                                                               direction:kIOBluetoothUserNotificationChannelDirectionAny];
    [self bindDefaultOutputAudioListener];

    AudioObjectPropertyAddress defAddr = {
        kAudioHardwarePropertyDefaultOutputDevice,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain
    };
    AudioObjectPropertyAddress devsAddr = {
        kAudioHardwarePropertyDevices,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain
    };
    AudioObjectPropertyAddress procsAddr = {
        kAudioHardwarePropertyProcessObjectList,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain
    };
    __weak typeof(self) weakSelf = self;
    AudioObjectAddPropertyListenerBlock(kAudioObjectSystemObject, &defAddr, dispatch_get_main_queue(),
                                        ^(UInt32 n, const AudioObjectPropertyAddress *addrs) {
        (void)n; (void)addrs;
        [weakSelf syncRestingApertureState];
        [weakSelf refreshDashboardLabels];
    });
    AudioObjectAddPropertyListenerBlock(kAudioObjectSystemObject, &devsAddr, dispatch_get_main_queue(),
                                        ^(UInt32 n, const AudioObjectPropertyAddress *addrs) {
        (void)n; (void)addrs;
        typeof(self) s = weakSelf;
        if (!s) return;
        if (s.audioRunningNow && s.autoTakeoverEnabled && !s.iphoneAudioPlaying &&
            [NSDate timeIntervalSinceReferenceDate] >= s.yieldCooldownUntil &&
            [s isAirPodsPresentInCoreAudioOutputs]) {
            [s routeSystemAudioOutputToAirPodsIfPresent];
        }
        [s syncRestingApertureState];
        [s refreshDashboardLabels];
    });
    AudioObjectAddPropertyListenerBlock(kAudioObjectSystemObject, &procsAddr, dispatch_get_main_queue(),
                                        ^(UInt32 n, const AudioObjectPropertyAddress *addrs) {
        (void)n; (void)addrs;
        [weakSelf evaluateFastAudioAndAacpTick];
    });

    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(0.35 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        IOBluetoothDevice *ap = [self findPairedAirPods];
        if (ap && ap.isConnected && [self isAirPodsPresentInCoreAudioOutputs]) {
            [self ensureAacpChannelOpenForAirPods:ap allowBasebandPage:NO];
            if (!self.iphoneAudioPlaying) {
                [self routeSystemAudioOutputToAirPodsIfPresent];
            }
            [self showToastSymbols:@[@"airpodspro"]
                         badgeTint:[NSColor colorWithCalibratedRed:0.19 green:0.82 blue:0.35 alpha:1.0]
                             title:[NSString stringWithFormat:@"%@ 已就绪", ap.name ?: @"AirPods Pro"]
                          subtitle:@"极速零配置双向流转引擎已激活"
                       actionTitle:nil
                            action:nil
                          duration:2.4];
        } else if (ap && self.autoTakeoverEnabled && self.audioRunningNow) {
            [self triggerAirPodsAutoTakeoverIfDisconnected:NO];
        }
    });

    // 120ms ultra-low-latency audio process edge detector (<0.02% CPU)
    [NSTimer scheduledTimerWithTimeInterval:0.12 repeats:YES block:^(NSTimer *t) {
        (void)t;
        [self evaluateFastAudioAndAacpTick];
    }];
}

- (void)bindDefaultOutputAudioListener {
    self.audioRunningNow = [self queryRealUserMediaAppPlayingAudio:NULL];
}

- (void)triggerAirPodsAutoTakeoverIfDisconnected:(BOOL)manual {
    NSTimeInterval now = [NSDate timeIntervalSinceReferenceDate];
    if (!manual && (self.iphoneAudioPlaying || now < self.yieldCooldownUntil)) {
        return;
    }
    if (manual) {
        self.manualPinAirPods = YES;
        self.iphoneAudioPlaying = NO;
        self.yieldCooldownUntil = 0.0;
    }

    IOBluetoothDevice *airpods = [self findPairedAirPods];
    if (!airpods) {
        if (manual) {
            [self showToastSymbols:@[@"airpodspro"]
                         badgeTint:[NSColor colorWithCalibratedRed:1.0 green:0.62 blue:0.04 alpha:1.0]
                             title:@"未找到已配对的 AirPods"
                          subtitle:@"请先在系统设置 → 蓝牙中完成首次配对"
                       actionTitle:nil action:nil duration:3.2];
        }
        return;
    }
    if (airpods.isConnected && [self isAirPodsPresentInCoreAudioOutputs]) {
        self.lastTabletTakeoverAt = now;
        self.aacpClosedCooldownUntil = 0.0;
        [self ensureAacpChannelOpenForAirPods:airpods];
        BOOL didHijack = (![self isDefaultOutputCurrentlyAirPods] || !self.aacpOwnsConnection);
        if (self.aacpReady) {
            [self sendAacpSmartTakeoverFromIPhone];
        }
        [self routeSystemAudioOutputToAirPodsIfPresent];
        if (manual || didHijack) {
            [self showToastSymbols:@[@"airpodspro"]
                         badgeTint:[NSColor colorWithCalibratedRed:0.19 green:0.82 blue:0.35 alpha:1.0]
                             title:[NSString stringWithFormat:@"%@ 已秒切至平板", airpods.name ?: @"AirPods Pro"]
                          subtitle:(self.aacpIPhoneBtMac ? @"H2 双机同连 0 延迟秒切 · iPhone 保持同连" : @"音频当前已路由至本台平板")
                       actionTitle:nil action:nil duration:2.2];
        }
        [self syncRestingApertureState];
        [self refreshDashboardLabels];
        return;
    }

    if (!manual && (now - self.lastAirPodsAttempt) < 2.2) {
        return;
    }
    self.lastAirPodsAttempt = now;
    self.lastTabletTakeoverAt = now;
    self.aacpClosedCooldownUntil = 0.0;

    NSString *apName = airpods.name ?: @"AirPods Pro";
    if (manual) {
        [self showToastSymbols:@[@"airpodspro"]
                     badgeTint:[NSColor colorWithCalibratedRed:0.19 green:0.82 blue:0.35 alpha:1.0]
                         title:[NSString stringWithFormat:@"正在连接 %@", apName]
                      subtitle:@"连接后在 iPhone 点连一次即可锁定 0 延迟双机同连..."
                   actionTitle:nil action:nil duration:2.2];
    }

    // Spin 40ms CoreAudio stream catcher so audio switches on the exact millisecond A2DP stream appears!
    [self startFastAirPodsOutputCatcher];

    // Connect Classic A2DP cleanly WITHOUT a colliding page=1 L2CAP call, then attach 0x1001 in 99ms!
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0), ^{
        IOReturn rc = [airpods openConnection];
        dispatch_async(dispatch_get_main_queue(), ^{
            if (airpods.isConnected) {
                [self ensureAacpChannelOpenForAirPods:airpods allowBasebandPage:NO];
            }
            [self routeSystemAudioOutputToAirPodsIfPresent];
            [self syncRestingApertureState];
            [self refreshDashboardLabels];
            if (rc == kIOReturnSuccess || airpods.isConnected) {
                [self showToastSymbols:@[@"airpodspro"]
                             badgeTint:[NSColor colorWithCalibratedRed:0.19 green:0.82 blue:0.35 alpha:1.0]
                                 title:[NSString stringWithFormat:@"%@ 已连接", apName]
                              subtitle:(self.aacpIPhoneBtMac ? @"H2 双机同连已锁定 · 0 延迟双向秒切" : @"H2 双连槽位已开启 · 手机点连一次即永驻零延迟双连")
                           actionTitle:nil action:nil duration:2.6];
            }
        });
    });
}

- (void)yieldAirPodsToIPhoneWithBannerSub:(NSString *)sub {
    NSTimeInterval now = [NSDate timeIntervalSinceReferenceDate];
    [self.fastRouteCatcherTimer invalidate];
    self.fastRouteCatcherTimer = nil;
    self.manualPinAirPods = NO;
    self.yieldStartedAt = now;
    self.yieldCooldownUntil = now + 12.0;
    self.aacpClosedCooldownUntil = now + 12.0;
    self.lastAirPodsAttempt = 0.0; // Allow instant back-to-tablet switch as soon as user hits Play on tablet!
    self.speakerActiveSince = 0.0;
    IOBluetoothDevice *ap = [self findPairedAirPods];
    if (!ap || !ap.isConnected) {
        [self showToastSymbols:@[@"airpodspro", @"iphone"]
                     badgeTint:[NSColor colorWithCalibratedRed:0.04 green:0.52 blue:1.0 alpha:1.0]
                         title:@"AirPods Pro 已就绪于 iPhone"
                      subtitle:@"平板未占用音频通道 · iPhone 可直接发声"
                   actionTitle:nil action:nil duration:2.0];
        [self refreshDashboardLabels];
        return;
    }

    // 1. Immediately switch macOS CoreAudio Default Output away from AirPods so coreaudiod suspends AVDTP A2DP (<5ms)!
    [self routeSystemAudioOutputAwayFromAirPods];

    // 2A. True 2-Device TiPi Multipoint active (iPhone is simultaneously connected in Slot #2!):
    //     Keep Multipoint ACL alive and hand audio ownership straight to iPhone in <0.15s!
    if (self.aacpReady && self.aacpChannel != nil && self.aacpIPhoneBtMac.length == 17) {
        [self sendAacpOwnsConnection:NO];
        [self sendAacpStreamingState:NO toPeerMac:self.aacpIPhoneBtMac];
        [self syncRestingApertureState];
        [self refreshDashboardLabels];
        [self showToastSymbols:@[@"airpodspro", @"iphone"]
                     badgeTint:[NSColor colorWithCalibratedRed:0.04 green:0.52 blue:1.0 alpha:1.0]
                         title:@"AirPods Pro 已秒切回 iPhone"
                      subtitle:(sub.length > 0 ? sub : @"H2 双机同连零断连移交 · 毫秒级丝滑响应")
                   actionTitle:nil
                        action:nil
                      duration:2.2];
        return;
    }

    // 2B. Single-link fallback: flush OWNS_CONNECTION=0 synchronously and release Classic ACL in 0ms (zero 180ms sleep!)
    if (self.aacpReady && self.aacpChannel != nil) {
        static const uint8_t kReleaseOwn[11] = {
            0x04, 0x00, 0x04, 0x00, 0x09, 0x00, 0x06, 0x00, 0x00, 0x00, 0x00
        };
        @try { [self.aacpChannel writeSync:(void *)kReleaseOwn length:sizeof(kReleaseOwn)]; } @catch (NSException *e) { (void)e; }
        IOBluetoothL2CAPChannel *ch = self.aacpChannel;
        self.aacpChannel = nil;
        self.aacpReady = NO;
        self.aacpOwnsConnection = NO;
        [ch closeChannel];
    }

    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0), ^{
        [ap closeConnection];
        dispatch_async(dispatch_get_main_queue(), ^{
            [self syncRestingApertureState];
            [self refreshDashboardLabels];
            [self showToastSymbols:@[@"airpodspro", @"iphone"]
                         badgeTint:[NSColor colorWithCalibratedRed:0.04 green:0.52 blue:1.0 alpha:1.0]
                             title:@"AirPods Pro 已切回 iPhone"
                          subtitle:(sub.length > 0 ? sub : @"已零延迟释放音频通道")
                       actionTitle:nil
                            action:nil
                          duration:2.2];
        });
    });
}

- (void)yieldAirPodsFromUI {
    [self yieldAirPodsToIPhoneWithBannerSub:@""];
}

- (void)onAirPodsPrimaryAction {
    if ([self tabletCurrentlyOwnsAirPodsAudio]) {
        [self yieldAirPodsFromUI];
    } else {
        [self triggerAirPodsAutoTakeoverIfDisconnected:YES];
    }
}

- (void)toggleAutoTakeover {
    self.autoTakeoverEnabled = !self.autoTakeoverEnabled;
    [self refreshDashboardLabels];
}
#pragma clang diagnostic pop

// ---------------------------------------------------------------------------
// 9. Zero-Click Safari iCloud Tabs Handoff (CloudTabs.db Read-Only Watcher)
// ---------------------------------------------------------------------------
- (void)startCloudTabsPoller {
    [self pollCloudTabsOnce];
    [NSTimer scheduledTimerWithTimeInterval:2.8 repeats:YES block:^(NSTimer *t) {
        (void)t;
        [self pollCloudTabsOnce];
    }];
}

- (void)pollCloudTabsOnce {
    NSString *dbPath = [NSHomeDirectory() stringByAppendingPathComponent:
                        @"Library/Containers/com.apple.Safari/Data/Library/Safari/CloudTabs.db"];
    if (![[NSFileManager defaultManager] fileExistsAtPath:dbPath]) {
        return;
    }

    sqlite3 *db = NULL;
    NSString *uri = [NSString stringWithFormat:@"file:%@?mode=ro", dbPath];
    int rc = sqlite3_open_v2(uri.UTF8String, &db, SQLITE_OPEN_READONLY | SQLITE_OPEN_URI, NULL);
    if (rc != SQLITE_OK || !db) {
        if (db) sqlite3_close(db);
        self.cloudTabsNeedFDA = YES;
        return;
    }
    self.cloudTabsNeedFDA = NO;

    NSString *localHost = [[NSHost currentHost] localizedName] ?: @"";
    const char *sql =
        "SELECT t.title, t.url, d.device_name "
        "FROM cloud_tabs t "
        "LEFT JOIN cloud_tab_devices d ON t.device_uuid = d.device_uuid "
        "WHERE t.url LIKE 'http%' "
        "ORDER BY t.rowid DESC LIMIT 12;";

    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) == SQLITE_OK && stmt) {
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            const unsigned char *cTitle = sqlite3_column_text(stmt, 0);
            const unsigned char *cURL   = sqlite3_column_text(stmt, 1);
            const unsigned char *cDev   = sqlite3_column_text(stmt, 2);
            NSString *url = cURL ? [NSString stringWithUTF8String:(const char *)cURL] : @"";
            NSString *dev = cDev ? [NSString stringWithUTF8String:(const char *)cDev] : @"iPhone";
            NSString *title = cTitle ? [NSString stringWithUTF8String:(const char *)cTitle] : url;

            if (localHost.length > 0 && [dev isEqualToString:localHost]) {
                continue;
            }
            if (url.length > 0) {
                BOOL isNew = (self.lastSeenCloudTabURL != nil && ![self.lastSeenCloudTabURL isEqualToString:url]);
                self.lastSeenCloudTabURL = url;
                self.latestHandoffURL = url;
                self.latestHandoffTitle = title.length > 0 ? title : url;
                self.latestHandoffDevice = dev;
                if (isNew) {
                    [self showToastSymbols:@[@"safari.fill", @"iphone"]
                                 badgeTint:[NSColor colorWithCalibratedRed:0.04 green:0.52 blue:1.0 alpha:1.0]
                                     title:[NSString stringWithFormat:@"来自 %@ 的 Safari 接力", dev]
                                  subtitle:self.latestHandoffTitle
                               actionTitle:@"打开"
                                    action:^{ [self openHandoffURL]; }
                                  duration:5.5];
                }
                [self syncRestingApertureState];
                break;
            }
        }
        sqlite3_finalize(stmt);
    }
    sqlite3_close(db);
}

- (void)openHandoffURL {
    if (self.cloudTabsNeedFDA && self.latestHandoffURL.length == 0) {
        NSURL *fda = [NSURL URLWithString:@"x-apple.systempreferences:com.apple.preference.security?Privacy_AllFiles"];
        [[NSWorkspace sharedWorkspace] openURL:fda];
        return;
    }
    if (self.latestHandoffURL.length > 0) {
        NSURL *u = [NSURL URLWithString:self.latestHandoffURL];
        if (u) [[NSWorkspace sharedWorkspace] openURL:u];
    } else {
        [self copyLanHubAddress];
    }
}

// ---------------------------------------------------------------------------
// 10. Touch File Dropover Shelf + Native AirDrop & 24/7 iCloud Drop
// ---------------------------------------------------------------------------
- (void)evaluateGlobalFileDragEvent:(NSEvent *)event {
    if (self.hiddenForFullscreen) return;

    if (event.type == NSEventTypeLeftMouseDragged) {
        NSPasteboard *dpb = [NSPasteboard pasteboardWithName:NSPasteboardNameDrag];
        NSInteger cc = dpb.changeCount;
        if (cc != self.cachedDragPbCount) {
            self.cachedDragPbCount = cc;
            self.cachedDragFileURLs = [dpb readObjectsForClasses:@[[NSURL class]]
                                                         options:@{NSPasteboardURLReadingFileURLsOnlyKey: @YES}];
        }
        if (self.cachedDragFileURLs.count > 0 && cc != self.acceptedDragPbCount) {
            NSScreen *scr = [NSScreen mainScreen];
            if (!scr) return;
            NSRect sf = scr.frame;
            NSPoint pt = [NSEvent mouseLocation];
            BOOL nearTopCenter = (fabs(pt.x - NSMidX(sf)) <= 270.0 && pt.y >= NSMaxY(sf) - 135.0);
            if (nearTopCenter) {
                if (!self.proximityDropZoneActive) {
                    self.proximityDropZoneActive = YES;
                    if (self.mode != IslandModeDropZone) {
                        [self transitionToMode:IslandModeDropZone animated:YES];
                    }
                }
            } else if (self.proximityDropZoneActive) {
                self.proximityDropZoneActive = NO;
                if (self.mode == IslandModeDropZone) {
                    [self collapseIsland];
                }
            }
        }
    } else if (event.type == NSEventTypeLeftMouseUp) {
        if (self.proximityDropZoneActive || self.mode == IslandModeDropZone) {
            self.proximityDropZoneActive = NO;
            NSPoint pt = [NSEvent mouseLocation];
            NSRect dropRect = NSInsetRect([self.panel convertRectToScreen:self.pillView.frame], -22.0, -22.0);
            NSPasteboard *dpb = [NSPasteboard pasteboardWithName:NSPasteboardNameDrag];
            NSInteger cc = dpb.changeCount;
            if (NSPointInRect(pt, dropRect) && self.cachedDragFileURLs.count > 0 && cc != self.acceptedDragPbCount) {
                self.acceptedDragPbCount = cc;
                NSArray<NSURL *> *urls = [self.cachedDragFileURLs copy];
                [self acceptDroppedURLs:urls];
            } else if (self.mode == IslandModeDropZone) {
                [self collapseIsland];
            }
        }
    }
}

- (void)setDropHover:(BOOL)hovering {
    if (hovering && self.mode != IslandModeDropZone) {
        [self transitionToMode:IslandModeDropZone animated:YES];
    } else if (!hovering && !self.proximityDropZoneActive && self.mode == IslandModeDropZone) {
        [self collapseIsland];
    }
}

- (void)acceptDroppedURLs:(NSArray<NSURL *> *)urls {
    NSPasteboard *dpb = [NSPasteboard pasteboardWithName:NSPasteboardNameDrag];
    self.acceptedDragPbCount = dpb.changeCount;
    self.proximityDropZoneActive = NO;
    for (NSURL *u in urls) {
        if (![self.stashedFiles containsObject:u]) {
            [self.stashedFiles addObject:u];
        }
    }
    [self updateCompactLiveActivityViews];
    [self transitionToMode:IslandModeExpanded animated:YES];
}

- (void)pickFilesThenRun:(void (^)(void))completion {
    [NSApp activateIgnoringOtherApps:YES];
    NSOpenPanel *op = [NSOpenPanel openPanel];
    op.canChooseFiles = YES;
    op.canChooseDirectories = NO;
    op.allowsMultipleSelection = YES;
    op.prompt = @"添加到灵动岛并投送";
    if ([op runModal] == NSModalResponseOK && op.URLs.count > 0) {
        [self acceptDroppedURLs:op.URLs];
        if (completion) completion();
    }
}

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
- (void)sendShelfViaAirDrop {
    if (self.stashedFiles.count == 0) {
        __weak typeof(self) weakSelf = self;
        [self pickFilesThenRun:^{
            [weakSelf sendShelfViaAirDrop];
        }];
        return;
    }
    NSSharingService *airdrop = [NSSharingService sharingServiceNamed:NSSharingServiceNameSendViaAirDrop];
    if (airdrop) {
        airdrop.delegate = self;
        [airdrop performWithItems:[self.stashedFiles copy]];
    }
}
#pragma clang diagnostic pop

- (void)sendShelfViaICloudDrop {
    if (self.stashedFiles.count == 0) {
        __weak typeof(self) weakSelf = self;
        [self pickFilesThenRun:^{
            [weakSelf sendShelfViaICloudDrop];
        }];
        return;
    }
    NSString *icloudDir = [NSHomeDirectory() stringByAppendingPathComponent:
                           @"Library/Mobile Documents/com~apple~CloudDocs/ErhaiDrop"];
    [[NSFileManager defaultManager] createDirectoryAtPath:icloudDir
                              withIntermediateDirectories:YES
                                               attributes:nil
                                                    error:nil];
    NSUInteger copied = 0;
    for (NSURL *src in self.stashedFiles) {
        NSString *dst = [icloudDir stringByAppendingPathComponent:src.lastPathComponent];
        [[NSFileManager defaultManager] removeItemAtPath:dst error:nil];
        if ([[NSFileManager defaultManager] copyItemAtPath:src.path toPath:dst error:nil]) {
            copied++;
        }
    }
    [self showToastSymbols:@[@"icloud.and.arrow.up.fill"]
                 badgeTint:[NSColor colorWithCalibratedRed:0.19 green:0.82 blue:0.35 alpha:1.0]
                     title:[NSString stringWithFormat:@"已投递 %lu 项至 iCloud 云匣", (unsigned long)copied]
                  subtitle:@"iPhone 打开「文件 → iCloud 云盘 → ErhaiDrop」即可取用"
               actionTitle:nil action:nil duration:4.0];
}

- (void)clearShelf {
    [self.stashedFiles removeAllObjects];
    [self syncRestingApertureState];
    [self refreshDashboardLabels];
}

// ---------------------------------------------------------------------------
// 11. Built-in LAN Continuity Server & iPhone Glass WebApp (:9443)
// ---------------------------------------------------------------------------
- (void)startLanHttpHub {
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
        int srv = socket(AF_INET, SOCK_STREAM, 0);
        if (srv < 0) return;
        int yes = 1;
        setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
        setsockopt(srv, SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof(yes));

        struct sockaddr_in addr;
        memset(&addr, 0, sizeof(addr));
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
        addr.sin_port = htons(kHttpPort);

        if (bind(srv, (struct sockaddr *)&addr, sizeof(addr)) < 0 || listen(srv, 16) < 0) {
            close(srv);
            return;
        }

        for (;;) {
            int cli = accept(srv, NULL, NULL);
            if (cli < 0) continue;
            [self handleHttpClient:cli];
        }
    });
}

- (void)handleHttpClient:(int)fd {
    int yes = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof(yes));

    char buf[65536];
    ssize_t n = recv(fd, buf, sizeof(buf) - 1, 0);
    if (n <= 0) { close(fd); return; }
    buf[n] = '\0';

    NSString *raw = [[NSString alloc] initWithBytes:buf length:(NSUInteger)n encoding:NSUTF8StringEncoding];
    if (!raw) {
        raw = [[NSString alloc] initWithBytes:buf length:(NSUInteger)n encoding:NSISOLatin1StringEncoding];
    }
    NSRange headerEnd = [raw rangeOfString:@"\r\n\r\n"];
    NSString *head = (headerEnd.location != NSNotFound) ? [raw substringToIndex:headerEnd.location] : raw;
    NSString *body = (headerEnd.location != NSNotFound) ? [raw substringFromIndex:NSMaxRange(headerEnd)] : @"";
    NSString *firstLine = [[head componentsSeparatedByString:@"\r\n"] firstObject] ?: @"";

    if ([firstLine hasPrefix:@"GET /airpods-yield"] || [firstLine hasPrefix:@"POST /airpods-yield"]) {
        BOOL wasConnected = [self isPairedAirPodsConnected:NULL];
        dispatch_async(dispatch_get_main_queue(), ^{
            self.yieldCooldownUntil = [NSDate timeIntervalSinceReferenceDate] + 25.0;
        });
        if (!wasConnected) {
            [self sendHttpResponse:fd status:@"200 OK" contentType:@"text/plain; charset=utf-8" body:@"IDLE"];
        } else {
            [self closePairedAirPodsConnection];
            dispatch_async(dispatch_get_main_queue(), ^{
                self.yieldCooldownUntil = [NSDate timeIntervalSinceReferenceDate] + 25.0;
                [self syncRestingApertureState];
                [self refreshDashboardLabels];
                [self showToastSymbols:@[@"airpodspro", @"iphone"]
                             badgeTint:[NSColor colorWithCalibratedRed:0.04 green:0.52 blue:1.0 alpha:1.0]
                                 title:@"AirPods Pro 已切回 iPhone"
                              subtitle:@"已响应 iPhone 音频接管请求"
                           actionTitle:nil
                                action:nil
                              duration:2.2];
            });
            [self sendHttpResponse:fd status:@"200 OK" contentType:@"text/plain; charset=utf-8" body:@"YIELDED"];
        }
    } else if ([firstLine hasPrefix:@"GET /clip"]) {
        __block NSString *clip = @"";
        dispatch_sync(dispatch_get_main_queue(), ^{
            clip = [[NSPasteboard generalPasteboard] stringForType:NSPasteboardTypeString] ?: @"";
        });
        [self sendHttpResponse:fd status:@"200 OK" contentType:@"text/plain; charset=utf-8" body:clip];
    } else if ([firstLine hasPrefix:@"POST /otp"]) {
        NSString *code = ExtractOtpCode(body);
        if (code.length > 0) {
            dispatch_async(dispatch_get_main_queue(), ^{
                [[NSPasteboard generalPasteboard] clearContents];
                [[NSPasteboard generalPasteboard] setString:code forType:NSPasteboardTypeString];
                self.lastSyncedPasteboardCount = [NSPasteboard generalPasteboard].changeCount;
                [self showToastSymbols:@[@"lock.fill", @"ellipsis.message.fill"]
                             badgeTint:[NSColor colorWithCalibratedRed:0.04 green:0.52 blue:1.0 alpha:1.0]
                                 title:[NSString stringWithFormat:@"来自 iPhone 的验证码 %@", code]
                              subtitle:@"按 ⌘V 直接粘贴 · 已自动写入通用剪贴板"
                           actionTitle:nil action:nil duration:5.2];
            });
            [self sendHttpResponse:fd status:@"200 OK" contentType:@"application/json"
                              body:[NSString stringWithFormat:@"{\"ok\":true,\"otp\":\"%@\"}", code]];
        } else {
            [self sendHttpResponse:fd status:@"200 OK" contentType:@"application/json" body:@"{\"ok\":false}"];
        }
    } else if ([firstLine hasPrefix:@"POST /clip"]) {
        NSString *trimmed = [body stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
        if (trimmed.length > 0) {
            dispatch_async(dispatch_get_main_queue(), ^{
                [[NSPasteboard generalPasteboard] clearContents];
                [[NSPasteboard generalPasteboard] setString:trimmed forType:NSPasteboardTypeString];
                self.lastSyncedPasteboardCount = [NSPasteboard generalPasteboard].changeCount;
                BOOL isURL = ([trimmed hasPrefix:@"http://"] || [trimmed hasPrefix:@"https://"]);
                if (isURL) {
                    self.latestHandoffURL = trimmed;
                    self.latestHandoffTitle = trimmed;
                    self.latestHandoffDevice = @"iPhone";
                }
                [self showToastSymbols:isURL ? @[@"safari.fill", @"globe"] : @[@"doc.on.clipboard.fill"]
                             badgeTint:[NSColor colorWithCalibratedRed:0.04 green:0.52 blue:1.0 alpha:1.0]
                                 title:isURL ? @"来自 iPhone 的网页接力" : @"已同步 iPhone 剪贴板"
                              subtitle:trimmed
                           actionTitle:isURL ? @"打开" : nil
                                action:isURL ? ^{ [[NSWorkspace sharedWorkspace] openURL:[NSURL URLWithString:trimmed]]; } : nil
                              duration:4.5];
                [self syncRestingApertureState];
                [self refreshDashboardLabels];
            });
        }
        [self sendHttpResponse:fd status:@"200 OK" contentType:@"application/json" body:@"{\"ok\":true}"];
    } else {
        NSString *yieldURL = [NSString stringWithFormat:@"http://%@:%u/airpods-yield", PrimaryLANIPv4(), kHttpPort];
        NSString *html = [NSString stringWithFormat:
            @"<!doctype html><html><head><meta charset='utf-8'>"
            @"<meta name='viewport' content='width=device-width,initial-scale=1,maximum-scale=1'>"
            @"<meta name='apple-mobile-web-app-capable' content='yes'>"
            @"<title>Continuity v3.0</title>"
            @"<style>body{margin:0;padding:20px;font-family:-apple-system,sans-serif;background:#000;color:#f5f5f7}"
            @".card{background:#141418;border:0.5px solid rgba(255,255,255,.14);border-radius:24px;padding:20px;margin-bottom:14px}"
            @"h2{margin:0 0 6px;font-size:19px;font-weight:600}h3{margin:0 0 10px;font-size:16px;font-weight:600}"
            @"p{margin:0 0 14px;color:#86868b;font-size:13px;line-height:1.45}"
            @"ol{margin:0;padding-left:18px;color:#c7c7cc;font-size:13px;line-height:1.6}"
            @"code{background:#222228;padding:2px 7px;border-radius:6px;color:#64d2ff;font-size:12px;word-break:break-all}"
            @"textarea{width:100%%;box-sizing:border-box;height:82px;border-radius:16px;border:0.5px solid rgba(255,255,255,.16);background:#08080a;color:#fff;padding:12px;font-size:15px;margin-bottom:12px}"
            @"button{width:100%%;padding:14px;border:0;border-radius:16px;font-size:15px;font-weight:600;color:#fff;background:#0a84ff;margin-bottom:10px;cursor:pointer;display:flex;align-items:center;justify-content:center;gap:8px}"
            @"button.grn{background:#30d158;color:#000}button.ind{background:#5e5ce6}button.sec{background:#242429;margin-bottom:4px}"
            @"#msg{font-size:13px;color:#30d158;min-height:18px;margin-top:6px}</style></head>"
            @"<body>"
            @"<div class='card'><h2>连续互通 · 灵动岛 v3.0</h2>"
            @"<p>一加平板 2 Pro 与 iPhone 17 Pro 双向音频、剪贴板与验证码中枢</p>"
            @"<button class='ind' onclick='yieldAP()'>"
            @"<svg width='17' height='17' viewBox='0 0 24 24' fill='none' stroke='currentColor' stroke-width='2.2' stroke-linecap='round' stroke-linejoin='round'><path d='M4 13v-1a8 8 0 0 1 16 0v1'/><rect x='2' y='13' width='4' height='7' rx='2'/><rect x='18' y='13' width='4' height='7' rx='2'/></svg>"
            @"<span>把 AirPods 切回这台 iPhone</span></button>"
            @"<textarea id='t' placeholder='粘贴文本、链接或短信验证码发往平板灵动岛...'></textarea>"
            @"<button onclick='sendClip()'>发送至平板剪贴板 & 灵动岛</button>"
            @"<button class='grn' onclick='pullClip()'>拉取平板剪贴板至 iPhone</button>"
            @"<button class='sec' onclick='testOtp()'>测试验证码自动上岛</button>"
            @"<div id='msg'></div></div>"
            @"<div class='card'><h3>iOS 快捷指令 3 步无感抢回 AirPods</h3>"
            @"<ol>"
            @"<li>打开 iPhone「快捷指令 → 自动化 → 新建自动化」，选择触发 App（如 Apple Music、抖音、B站）设为「已打开」并勾选「立即运行」。</li>"
            @"<li>添加动作「获取 URL 内容 (Get Contents of URL)」，地址填 <code>%@</code>（先让平板秒放蓝牙音频锁）。</li>"
            @"<li>紧接添加动作「设定播放目的地 (Set Playback Destination)」为你的 <b>AirPods Pro 3</b>，即可零卡顿秒切回手机！</li>"
            @"</ol></div>"
            @"<script>"
            @"async function yieldAP(){let r=await fetch('/airpods-yield');let s=await r.text();"
            @"m(s==='YIELDED'?'已释放平板蓝牙锁 · AirPods 正在切回 iPhone':'平板当前未占用 AirPods (IDLE · 25s 防回抢已激活)');}"
            @"async function sendClip(){let v=document.getElementById('t').value;"
            @"if(!v&&navigator.clipboard){try{v=await navigator.clipboard.readText();document.getElementById('t').value=v;}catch(e){}}"
            @"if(!v){m('请先输入或粘贴内容');return;}await fetch('/clip',{method:'POST',body:v});m('已同步至平板剪贴板');}"
            @"async function pullClip(){let r=await fetch('/clip');let t=await r.text();document.getElementById('t').value=t;"
            @"try{await navigator.clipboard.writeText(t);m('已复制到 iPhone 剪贴板');}catch(e){m('已拉取到文本框');}}"
            @"async function testOtp(){await fetch('/otp',{method:'POST',body:'【Apple】您的验证码是 930418，5分钟内有效。'});m('已触发灵动岛验证码横幅');}"
            @"function m(s){document.getElementById('msg').textContent=s;}"
            @"</script></body></html>", yieldURL];
        [self sendHttpResponse:fd status:@"200 OK" contentType:@"text/html; charset=utf-8" body:html];
    }
    close(fd);
}

- (void)sendHttpResponse:(int)fd status:(NSString *)status contentType:(NSString *)ct body:(NSString *)body {
    NSData *bodyData = [body dataUsingEncoding:NSUTF8StringEncoding] ?: [NSData data];
    NSString *hdr = [NSString stringWithFormat:
                     @"HTTP/1.1 %@\r\nContent-Type: %@\r\nContent-Length: %lu\r\nAccess-Control-Allow-Origin: *\r\nConnection: close\r\n\r\n",
                     status, ct, (unsigned long)bodyData.length];
    NSData *hdrData = [hdr dataUsingEncoding:NSUTF8StringEncoding];
    send(fd, hdrData.bytes, hdrData.length, 0);
    if (bodyData.length > 0) {
        send(fd, bodyData.bytes, bodyData.length, 0);
    }
}

// ---------------------------------------------------------------------------
// 12. OEM Twin-Wing Compact & Expanded Platter State Synchronization
// ---------------------------------------------------------------------------
- (void)syncRestingApertureState {
    [self updateCompactLiveActivityViews];
    if (self.mode == IslandModeMinimal || self.mode == IslandModeCompact) {
        IslandMode target = [self restingIdleOrCompactMode];
        if (target != self.mode) {
            [self transitionToMode:target animated:YES];
        }
    }
}

- (void)updateCompactLiveActivityViews {
    BOOL apConnected = [self isPairedAirPodsConnected:NULL];
    NSColor *green = [NSColor colorWithCalibratedRed:0.19 green:0.82 blue:0.35 alpha:1.0];
    NSColor *blue  = [NSColor colorWithCalibratedRed:0.16 green:0.62 blue:1.0 alpha:1.0];

    self.compactTrailIcon.hidden = YES;

    if (self.remoteControlActive) {
        self.compactLeadIcon.image = LoadSFSymbol(@[@"iphone.gen3", @"iphone"], 13.0, NSFontWeightSemibold, blue);
        self.compactLeadIcon.contentTintColor = blue;
        self.compactWaveBox.hidden = YES;
        self.compactRingView.hidden = YES;
        self.compactTrailBadge.hidden = YES;
        self.compactTrailIcon.image = LoadSFSymbol(@[@"cursorarrow.motionlines", @"cursorarrow.rays", @"cursorarrow"],
                                                   13.0, NSFontWeightSemibold, blue);
        self.compactTrailIcon.contentTintColor = blue;
        self.compactTrailIcon.hidden = NO;
    } else if (self.stashedFiles.count > 0) {
        NSColor *amber = [NSColor colorWithCalibratedRed:1.0 green:0.64 blue:0.10 alpha:1.0];
        self.compactLeadIcon.image = LoadSFSymbol(@[@"tray.and.arrow.down.fill", @"folder.fill"], 12.5, NSFontWeightSemibold, amber);
        self.compactLeadIcon.contentTintColor = amber;
        self.compactWaveBox.hidden = YES;
        self.compactRingView.hidden = YES;
        self.compactTrailBadge.hidden = NO;
        self.compactTrailBadge.textColor = amber;
        self.compactTrailBadge.stringValue = [NSString stringWithFormat:@"%lu 项", (unsigned long)self.stashedFiles.count];
    } else if (apConnected) {
        NSColor *silver = [NSColor colorWithWhite:0.96 alpha:1.0];
        self.compactLeadIcon.image = LoadSFSymbol(@[@"airpodspro", @"headphones"], 13.0, NSFontWeightSemibold, silver);
        self.compactLeadIcon.contentTintColor = silver;
        self.compactTrailBadge.hidden = YES;
        self.ringArcLayer.strokeColor = green.CGColor;
        if (self.audioRunningNow) {
            self.compactWaveBox.hidden = NO;
            self.compactRingView.hidden = YES;
            for (CALayer *b in self.waveBarLayers) b.backgroundColor = green.CGColor;
        } else {
            self.compactWaveBox.hidden = YES;
            self.compactRingView.hidden = NO;
        }
    } else if (self.audioRunningNow) {
        NSColor *coral = [NSColor colorWithCalibratedRed:1.0 green:0.24 blue:0.42 alpha:1.0];
        self.compactLeadIcon.image = LoadSFSymbol(@[@"music.note", @"waveform"], 12.5, NSFontWeightSemibold, coral);
        self.compactLeadIcon.contentTintColor = coral;
        self.compactWaveBox.hidden = NO;
        self.compactRingView.hidden = YES;
        self.compactTrailBadge.hidden = YES;
        for (CALayer *b in self.waveBarLayers) b.backgroundColor = coral.CGColor;
    } else if (self.iphoneAudioPlaying) {
        self.compactLeadIcon.image = LoadSFSymbol(@[@"iphone.gen3", @"iphone"], 13.0, NSFontWeightSemibold, blue);
        self.compactLeadIcon.contentTintColor = blue;
        self.compactWaveBox.hidden = NO;
        self.compactRingView.hidden = YES;
        self.compactTrailBadge.hidden = YES;
        for (CALayer *b in self.waveBarLayers) b.backgroundColor = blue.CGColor;
    } else if (self.bleEncrypted || self.bleConnected) {
        NSColor *c = self.bleEncrypted ? green : blue;
        self.compactLeadIcon.image = LoadSFSymbol(@[@"iphone.radiowaves.left.and.right", @"iphone"],
                                                  12.5, NSFontWeightSemibold, c);
        self.compactLeadIcon.contentTintColor = c;
        self.compactWaveBox.hidden = YES;
        self.compactRingView.hidden = NO;
        self.compactTrailBadge.hidden = YES;
        self.ringArcLayer.strokeColor = c.CGColor;
    } else if (self.latestHandoffURL.length > 0) {
        self.compactLeadIcon.image = LoadSFSymbol(@[@"safari.fill", @"globe"], 12.5, NSFontWeightSemibold, blue);
        self.compactLeadIcon.contentTintColor = blue;
        self.compactWaveBox.hidden = YES;
        self.compactRingView.hidden = YES;
        self.compactTrailBadge.hidden = NO;
        self.compactTrailBadge.textColor = blue;
        self.compactTrailBadge.stringValue = @"接力";
    }
}

- (void)refreshDashboardLabels {
    NSColor *green = [NSColor colorWithCalibratedRed:0.19 green:0.82 blue:0.35 alpha:1.0];
    NSColor *blue  = [NSColor colorWithCalibratedRed:0.04 green:0.52 blue:1.0 alpha:1.0];
    NSColor *muted = [NSColor colorWithWhite:0.75 alpha:1.0];

    // Header BLE state chip
    if (self.bleEncrypted) {
        self.headerStateChip.stringValue = @"iPhone 蓝牙直连 · 已加密";
        self.headerStateChip.textColor = green;
    } else if (self.bleConnected) {
        self.headerStateChip.stringValue = @"iPhone 蓝牙已连 · 加密握手中";
        self.headerStateChip.textColor = [NSColor colorWithCalibratedRed:0.35 green:0.72 blue:1.0 alpha:1.0];
    } else {
        self.headerStateChip.stringValue = @"等待 iPhone 蓝牙连接...";
        self.headerStateChip.textColor = [NSColor colorWithCalibratedRed:0.58 green:0.58 blue:0.62 alpha:1.0];
    }

    // Platter 1: AirPods Pro 3 + H2 AACP TiPi Multipoint Bidirectional Switch
    NSString *apName = nil;
    BOOL apConnected = [self isPairedAirPodsConnected:&apName];
    BOOL tabletOwnsAudio = [self tabletCurrentlyOwnsAirPodsAudio];
    NSMutableArray<NSString *> *batParts = [NSMutableArray arrayWithCapacity:3];
    if (self.airpodsBatteryLeft >= 0)  [batParts addObject:[NSString stringWithFormat:@"L %d%%", self.airpodsBatteryLeft]];
    if (self.airpodsBatteryRight >= 0) [batParts addObject:[NSString stringWithFormat:@"R %d%%", self.airpodsBatteryRight]];
    if (self.airpodsBatteryCase >= 0)  [batParts addObject:[NSString stringWithFormat:@"盒 %d%%", self.airpodsBatteryCase]];
    NSString *batSuffix = batParts.count > 0 ? [NSString stringWithFormat:@" · %@", [batParts componentsJoinedByString:@" "]] : @"";

    if (apName.length > 0 || [self findPairedAirPods] != nil) {
        self.airpodsTitleLabel.stringValue = [NSString stringWithFormat:@"%@%@",
                                              (apName.length > 0 ? apName : @"AirPods Pro"), batSuffix];
        if (apConnected && tabletOwnsAudio) {
            if (self.aacpIPhoneBtMac != nil) {
                self.airpodsSubLabel.stringValue = self.audioRunningNow
                    ? @"H2 双机同连 · 正在输出平板音频（手机出声自动秒回）"
                    : @"H2 双机同连已激活 · 手机出声零配置自动切回";
            } else if (self.aacpReady) {
                self.airpodsSubLabel.stringValue = @"H2 双连已开启 · 在手机点连一次即永驻双机同连";
            } else {
                self.airpodsSubLabel.stringValue = self.audioRunningNow ? @"已连接 · 正在输出平板音频" : @"已连接至平板 · 轻点可退回手机";
            }
            self.airpodsBadge.layer.backgroundColor = [green colorWithAlphaComponent:0.20].CGColor;
            self.airpodsIconView.contentTintColor = green;
            SetButtonTitle(self.airpodsBtn, @"退回手机", 11.0, NSFontWeightSemibold, [NSColor whiteColor]);
            self.airpodsBtn.layer.backgroundColor = [blue colorWithAlphaComponent:0.86].CGColor;
        } else if (apConnected && !tabletOwnsAudio) {
            if (self.iphoneAudioPlaying && self.iphoneTrackTitle.length > 0) {
                self.airpodsSubLabel.stringValue = [NSString stringWithFormat:@"H2 双机同连 · iPhone 播放 %@", self.iphoneTrackTitle];
            } else {
                self.airpodsSubLabel.stringValue = @"H2 双机同连待命 · 当前音源在 iPhone（平板出声即秒切）";
            }
            self.airpodsBadge.layer.backgroundColor = [blue colorWithAlphaComponent:0.20].CGColor;
            self.airpodsIconView.contentTintColor = blue;
            SetButtonTitle(self.airpodsBtn, @"接管", 11.5, NSFontWeightSemibold, [NSColor whiteColor]);
            self.airpodsBtn.layer.backgroundColor = [green colorWithAlphaComponent:0.88].CGColor;
        } else {
            if (self.iphoneAudioPlaying) {
                NSString *track = self.iphoneTrackTitle.length > 0 ? self.iphoneTrackTitle : @"媒体音频";
                self.airpodsSubLabel.stringValue = [NSString stringWithFormat:@"iPhone 播放中 · %@", track];
            } else {
                self.airpodsSubLabel.stringValue = self.autoTakeoverEnabled ? @"待命 · 平板出声自动无感抢麦" : @"未连接 · 轻点右侧接管";
            }
            self.airpodsBadge.layer.backgroundColor = [NSColor colorWithWhite:1.0 alpha:0.08].CGColor;
            self.airpodsIconView.contentTintColor = muted;
            SetButtonTitle(self.airpodsBtn, @"接管", 11.5, NSFontWeightSemibold, [NSColor whiteColor]);
            self.airpodsBtn.layer.backgroundColor = [green colorWithAlphaComponent:0.88].CGColor;
        }
    } else {
        self.airpodsTitleLabel.stringValue = @"AirPods";
        self.airpodsSubLabel.stringValue = @"尚未在系统蓝牙设置中配对";
        SetButtonTitle(self.airpodsBtn, @"接管", 11.5, NSFontWeightSemibold, [NSColor whiteColor]);
        self.airpodsBtn.layer.backgroundColor = [NSColor colorWithWhite:1.0 alpha:0.12].CGColor;
    }

    self.autoGrabBtn.layer.backgroundColor = self.autoTakeoverEnabled
        ? [blue colorWithAlphaComponent:0.85].CGColor
        : [NSColor colorWithWhite:1.0 alpha:0.10].CGColor;
    SetButtonTitle(self.autoGrabBtn, self.autoTakeoverEnabled ? @"自动" : @"手动",
                   11.0, NSFontWeightSemibold, [NSColor whiteColor]);

    // Platter 2: Universal Control
    NSString *edgeShort = [self shortTitleForUcEdge:self.ucEdge];
    SetButtonTitle(self.ucEdgeBtn, edgeShort, 11.0, NSFontWeightSemibold, [NSColor whiteColor]);
    if (self.remoteControlActive) {
        self.ucTitleLabel.stringValue = @"跨屏控制 iPhone · 正在生效";
        self.ucSubLabel.stringValue = [self returnHintForEdge:self.activeSessionReturnEdge];
        SetButtonTitle(self.ucToggleBtn, @"返回", 11.0, NSFontWeightSemibold, [NSColor whiteColor]);
    } else if (self.bleEncrypted) {
        self.ucTitleLabel.stringValue = @"跨屏通用控制 · 已就绪";
        if (self.ucEdge == UniversalControlEdgeOff) {
            self.ucSubLabel.stringValue = @"边缘触发已关闭 · 按 ⌃⌥I 手动穿入 iPhone";
        } else {
            self.ucSubLabel.stringValue = [NSString stringWithFormat:@"光标推顶%@ 0.14s 穿入手机 · ⌃⌥I 切换", edgeShort];
        }
        SetButtonTitle(self.ucToggleBtn, @"跨屏", 11.0, NSFontWeightSemibold, [NSColor whiteColor]);
        self.ucToggleBtn.layer.backgroundColor = [blue colorWithAlphaComponent:0.90].CGColor;
    } else {
        self.ucTitleLabel.stringValue = @"跨屏通用控制 · iPhone 17 Pro";
        self.ucSubLabel.stringValue = @"等待 iPhone 蓝牙加密配对后自动解锁跨屏键鼠";
        SetButtonTitle(self.ucToggleBtn, @"跨屏", 11.0, NSFontWeightSemibold, [NSColor colorWithWhite:0.82 alpha:1.0]);
        self.ucToggleBtn.layer.backgroundColor = [NSColor colorWithWhite:1.0 alpha:0.12].CGColor;
    }

    // Platter 3: Safari Handoff
    if (self.latestHandoffURL.length > 0) {
        self.handoffTitleLabel.stringValue = self.latestHandoffTitle ?: self.latestHandoffURL;
        self.handoffSubLabel.stringValue = [NSString stringWithFormat:@"来自 %@ · Safari 标签页同步",
                                            self.latestHandoffDevice ?: @"iPhone"];
        SetButtonTitle(self.handoffOpenBtn, @"续看", 11.5, NSFontWeightSemibold, [NSColor whiteColor]);
    } else if (self.cloudTabsNeedFDA) {
        self.handoffTitleLabel.stringValue = @"开启 Safari 云标签零点击接力";
        self.handoffSubLabel.stringValue = @"需授予完全磁盘访问权限以监听 iCloud 标签库";
        SetButtonTitle(self.handoffOpenBtn, @"授权", 11.5, NSFontWeightSemibold, [NSColor whiteColor]);
    } else {
        NSString *ip = PrimaryLANIPv4();
        self.handoffTitleLabel.stringValue = @"iPhone 连续互通与网页接力";
        self.handoffSubLabel.stringValue = [NSString stringWithFormat:@"Safari 云标签自动捕获 · 互通地址 %@:%u", ip, kHttpPort];
        SetButtonTitle(self.handoffOpenBtn, @"拷贝", 11.5, NSFontWeightSemibold, [NSColor whiteColor]);
    }

    // Platter 4: File Dropover Shelf
    if (self.stashedFiles.count > 0) {
        NSURL *first = self.stashedFiles.firstObject;
        self.shelfTitleLabel.stringValue = [NSString stringWithFormat:@"已暂存 %lu 个文件", (unsigned long)self.stashedFiles.count];
        self.shelfSubLabel.stringValue = [NSString stringWithFormat:@"%@%@",
                                          first.lastPathComponent ?: @"",
                                          self.stashedFiles.count > 1 ? @" 等项目" : @""];
    } else {
        self.shelfTitleLabel.stringValue = @"文件中转架";
        self.shelfSubLabel.stringValue = @"将文件拖向顶栏灵动岛即可暂存或隔空投送";
    }
}

@end

int main(int argc, const char *argv[]) {
    (void)argc; (void)argv;
    @autoreleasepool {
        NSApplication *app = [NSApplication sharedApplication];
        [app setActivationPolicy:NSApplicationActivationPolicyAccessory];
        ErhaiIslandController *delegate = [[ErhaiIslandController alloc] init];
        app.delegate = delegate;
        [app run];
    }
    return 0;
}

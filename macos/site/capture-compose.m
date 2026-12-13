/*
 * Studio 1080p frame compositor for macos/site/capture.py.
 *
 * Reads a JSON storyboard (argv[1]) describing segments of captured Shoe
 * window PNGs, smooth zoom/pan, opacity, and pill captions with macOS keycaps,
 * and streams raw 1920x1080 BGRA frames directly to stdout for ffmpeg.
 *
 * Optional: --poster <png_path> <segment_index> <t> writes a single PNG frame.
 */

#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>
#import <CoreText/CoreText.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static int WIDTH = 2304;
static int HEIGHT = 1296;
static CGImageRef BG_IMAGE = NULL;

static double
ease_in_out(double t)
{
    if (t <= 0.0) return 0.0;
    if (t >= 1.0) return 1.0;
    return t < 0.5 ? 4.0 * t * t * t : 1.0 - pow(-2.0 * t + 2.0, 3.0) / 2.0;
}

/* Matches Shoe's exact split animation curve from macos/split-view.m: cubic-bezier(0.23, 1.0, 0.32, 1.0) */
static double
shoe_split_ease(double x)
{
    if (x <= 0.0) return 0.0;
    if (x >= 1.0) return 1.0;
    const double x1 = 0.23, y1 = 1.0, x2 = 0.32, y2 = 1.0;
    double t = x;
    for (int i = 0; i < 8; i++) {
        double u = 1.0 - t;
        double bx = 3.0 * u * u * t * x1 + 3.0 * u * t * t * x2 + t * t * t;
        double dbx = 3.0 * u * u * x1 + 6.0 * u * t * (x2 - x1) + 3.0 * t * t * (1.0 - x2);
        if (fabs(dbx) < 1e-6) break;
        t = fmin(1.0, fmax(0.0, t - (bx - x) / dbx));
    }
    double u = 1.0 - t;
    return 3.0 * u * u * t * y1 + 3.0 * u * t * t * y2 + t * t * t;
}

static double
lerp(double a, double b, double t)
{
    return a + (b - a) * t;
}

static CGImageRef
load_png(id pathObj, NSMutableDictionary<NSString *, id> *cache)
{
    if (![pathObj isKindOfClass:[NSString class]])
        return NULL;
    NSString *path = (NSString *)pathObj;
    if (path.length == 0)
        return NULL;
    id cached = cache[path];
    if (cached != nil)
        return (__bridge CGImageRef)cached;

    NSData *data = [NSData dataWithContentsOfFile:path];
    if (data == nil) {
        fprintf(stderr, "capture-compose: failed to read %s\n", path.UTF8String);
        return NULL;
    }
    CGDataProviderRef prov = CGDataProviderCreateWithCFData((__bridge CFDataRef)data);
    CGImageRef img = CGImageCreateWithPNGDataProvider(prov, NULL, true, kCGRenderingIntentDefault);
    CGDataProviderRelease(prov);
    if (img != NULL) {
        cache[path] = (__bridge_transfer id)img;
        return (__bridge CGImageRef)cache[path];
    }
    return NULL;
}

static CGImageRef
load_image_file(NSString *path)
{
    if (path == nil || path.length == 0)
        return NULL;
    NSImage *nsImg = [[NSImage alloc] initWithContentsOfFile:path];
    if (nsImg == nil)
        return NULL;
    NSRect r = NSMakeRect(0, 0, nsImg.size.width, nsImg.size.height);
    CGImageRef cg = [nsImg CGImageForProposedRect:&r context:nil hints:nil];
    if (cg != NULL)
        CGImageRetain(cg);
    return cg;
}

static void
draw_backdrop(CGContextRef ctx, CGColorSpaceRef cs)
{
    if (BG_IMAGE != NULL) {
        CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
        CGContextDrawImage(ctx, CGRectMake(0, 0, WIDTH, HEIGHT), BG_IMAGE);
        return;
    }

    (void)cs;
    CGContextSetRGBFillColor(ctx, 0.04, 0.04, 0.045, 1.0);
    CGContextFillRect(ctx, CGRectMake(0, 0, WIDTH, HEIGHT));
}

static CTLineRef
create_line(NSString *text, CGFloat size, NSFontWeight weight, CGFloat alpha)
{
    NSFont *font = [NSFont systemFontOfSize:size weight:weight];
    NSColor *color = [NSColor colorWithWhite:0.96 alpha:alpha];
    NSDictionary *attrs = @{
        NSFontAttributeName: font,
        NSForegroundColorAttributeName: color,
    };
    NSAttributedString *as = [[NSAttributedString alloc] initWithString:text attributes:attrs];
    return CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)as);
}

static void
draw_caption_pill(CGContextRef ctx, NSString *text, NSArray<NSString *> *keys, double alpha)
{
    if ((text == nil || text.length == 0) || alpha <= 0.005)
        return;

    CGContextSaveGState(ctx);
    CGContextSetAlpha(ctx, alpha);

    CTLineRef textLine = create_line(text, 34.0, NSFontWeightMedium, 0.96);
    CGFloat textAscent = 0, textDescent = 0, textLeading = 0;
    double textW = CTLineGetTypographicBounds(textLine, &textAscent, &textDescent, &textLeading);

    NSMutableArray<NSNumber *> *keyWidths = [NSMutableArray array];
    CGFloat keysTotalW = 0;
    const CGFloat keyH = 46.0;
    const CGFloat keyGap = 10.0;
    for (NSUInteger i = 0; i < keys.count; i++) {
        CTLineRef kl = create_line(keys[i], 26.0, NSFontWeightMedium, 0.94);
        double kw = CTLineGetTypographicBounds(kl, NULL, NULL, NULL);
        CFRelease(kl);
        CGFloat boxW = fmax(46.0, ceil(kw) + 22.0);
        [keyWidths addObject:@(boxW)];
        keysTotalW += boxW + (i > 0 ? keyGap : 0.0);
    }

    const CGFloat padX = 34.0;
    const CGFloat textToKeys = keys.count > 0 ? 20.0 : 0.0;
    const CGFloat pillW = ceil(padX * 2.0 + textW + textToKeys + keysTotalW);
    const CGFloat pillH = 80.0;
    const CGFloat pillX = floor((WIDTH - pillW) * 0.5);
    const CGFloat pillY = 38.0;
    const CGRect pillRect = CGRectMake(pillX, pillY, pillW, pillH);
    CGPathRef pillPath = CGPathCreateWithRoundedRect(pillRect, pillH * 0.5, pillH * 0.5, NULL);

    /* Pill drop shadow + dark glass fill */
    CGContextSaveGState(ctx);
    CGColorRef shadow = CGColorCreateSRGB(0.0, 0.0, 0.0, 0.62);
    CGContextSetShadowWithColor(ctx, CGSizeMake(0, -10), 28.0, shadow);
    CGColorRelease(shadow);
    CGContextSetRGBFillColor(ctx, 0.075, 0.075, 0.088, 0.92);
    CGContextAddPath(ctx, pillPath);
    CGContextFillPath(ctx);
    CGContextRestoreGState(ctx);

    /* Crisp pill rim */
    CGContextSetRGBStrokeColor(ctx, 1.0, 1.0, 1.0, 0.18);
    CGContextSetLineWidth(ctx, 1.5);
    CGPathRef rimPath = CGPathCreateWithRoundedRect(
        CGRectInset(pillRect, 0.75, 0.75), pillH * 0.5 - 0.75, pillH * 0.5 - 0.75, NULL);
    CGContextAddPath(ctx, rimPath);
    CGContextStrokePath(ctx);
    CGPathRelease(rimPath);
    CGPathRelease(pillPath);

    /* Caption text: optically centered by cap height so descenders never shift baseline */
    NSFont *capFont = [NSFont systemFontOfSize:34.0 weight:NSFontWeightMedium];
    CGFloat baselineY = pillY + (pillH - capFont.capHeight) * 0.5;
    CGContextSetTextMatrix(ctx, CGAffineTransformIdentity);
    CGContextSetTextPosition(ctx, pillX + padX, baselineY);
    CTLineDraw(textLine, ctx);
    CFRelease(textLine);

    /* Keycaps: center each symbol/letter by its exact glyph ink bounds */
    CGFloat kx = pillX + padX + textW + textToKeys;
    const CGFloat ky = pillY + (pillH - keyH) * 0.5;
    for (NSUInteger i = 0; i < keys.count; i++) {
        CGFloat boxW = keyWidths[i].doubleValue;
        CGRect kr = CGRectMake(kx, ky, boxW, keyH);
        CGPathRef kp = CGPathCreateWithRoundedRect(kr, 10.0, 10.0, NULL);
        CGContextSetRGBFillColor(ctx, 1.0, 1.0, 1.0, 0.09);
        CGContextAddPath(ctx, kp);
        CGContextFillPath(ctx);
        CGContextSetRGBStrokeColor(ctx, 1.0, 1.0, 1.0, 0.22);
        CGContextSetLineWidth(ctx, 1.25);
        CGContextAddPath(ctx, kp);
        CGContextStrokePath(ctx);
        CGPathRelease(kp);

        CTLineRef kl = create_line(keys[i], 26.0, NSFontWeightMedium, 0.95);
        CGRect gb = CTLineGetBoundsWithOptions(kl, kCTLineBoundsUseGlyphPathBounds);
        CGFloat kbase = ky + (keyH - gb.size.height) * 0.5 - gb.origin.y;
        CGFloat kxDraw = kx + (boxW - gb.size.width) * 0.5 - gb.origin.x;
        CGContextSetTextMatrix(ctx, CGAffineTransformIdentity);
        CGContextSetTextPosition(ctx, kxDraw, kbase);
        CTLineDraw(kl, ctx);
        CFRelease(kl);

        kx += boxW + keyGap;
    }

    CGContextRestoreGState(ctx);
}

static CTLineRef
create_mono_line(NSString *text, CGFloat size, NSColor *color)
{
    NSFont *font = [NSFont monospacedSystemFontOfSize:size weight:NSFontWeightRegular];
    NSDictionary *attrs = @{
        NSFontAttributeName: font,
        NSForegroundColorAttributeName: color,
    };
    NSAttributedString *as = [[NSAttributedString alloc] initWithString:text attributes:attrs];
    return CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)as);
}

static void
draw_detached_card(CGContextRef ctx, NSDictionary *overlay, double alpha)
{
    if (overlay == nil || alpha <= 0.005)
        return;

    NSString *eyebrow = [overlay[@"eyebrow"] isKindOfClass:[NSString class]] ? overlay[@"eyebrow"] : @"";
    NSString *status = [overlay[@"status"] isKindOfClass:[NSString class]] ? overlay[@"status"] : @"";
    NSString *detail = [overlay[@"detail"] isKindOfClass:[NSString class]] ? overlay[@"detail"] : @"";

    CGContextSaveGState(ctx);
    CGContextSetAlpha(ctx, alpha);

    const CGFloat cardW = 480.0;
    const CGFloat cardH = 148.0;
    const CGFloat cardX = floor((WIDTH - cardW) * 0.5);
    const CGFloat cardY = floor((HEIGHT - cardH) * 0.5 + 42.0);
    const CGRect cardRect = CGRectMake(cardX, cardY, cardW, cardH);
    CGPathRef cardPath = CGPathCreateWithRoundedRect(cardRect, 18.0, 18.0, NULL);

    /* Soft shadow + dark glass card fill */
    CGContextSaveGState(ctx);
    CGColorRef shadow = CGColorCreateSRGB(0.0, 0.0, 0.0, 0.55);
    CGContextSetShadowWithColor(ctx, CGSizeMake(0, -14), 36.0, shadow);
    CGColorRelease(shadow);
    CGContextSetRGBFillColor(ctx, 0.095, 0.095, 0.108, 0.94);
    CGContextAddPath(ctx, cardPath);
    CGContextFillPath(ctx);
    CGContextRestoreGState(ctx);

    /* Subtle hairline rim */
    CGContextSetRGBStrokeColor(ctx, 1.0, 1.0, 1.0, 0.14);
    CGContextSetLineWidth(ctx, 1.2);
    CGPathRef rimPath = CGPathCreateWithRoundedRect(CGRectInset(cardRect, 0.6, 0.6), 17.4, 17.4, NULL);
    CGContextAddPath(ctx, rimPath);
    CGContextStrokePath(ctx);
    CGPathRelease(rimPath);
    CGPathRelease(cardPath);

    /* Row 1: Eyebrow ("Shoe quit · ⌘Q") */
    if (eyebrow.length > 0) {
        CTLineRef line = create_line(eyebrow, 15.0, NSFontWeightMedium, 0.52);
        double w = CTLineGetTypographicBounds(line, NULL, NULL, NULL);
        NSFont *f = [NSFont systemFontOfSize:15.0 weight:NSFontWeightMedium];
        CGFloat y = cardY + cardH - 34.0 - f.capHeight * 0.5;
        CGContextSetTextMatrix(ctx, CGAffineTransformIdentity);
        CGContextSetTextPosition(ctx, cardX + (cardW - w) * 0.5, y);
        CTLineDraw(line, ctx);
        CFRelease(line);
    }

    /* Row 2: Live green dot + "shoed · 3 sessions running" */
    if (status.length > 0) {
        CTLineRef line = create_line(status, 22.0, NSFontWeightSemibold, 0.95);
        double w = CTLineGetTypographicBounds(line, NULL, NULL, NULL);
        const CGFloat dotD = 10.0;
        const CGFloat dotGap = 11.0;
        const CGFloat totalW = dotD + dotGap + w;
        const CGFloat startX = cardX + (cardW - totalW) * 0.5;
        NSFont *f = [NSFont systemFontOfSize:22.0 weight:NSFontWeightSemibold];
        const CGFloat centerY = cardY + cardH * 0.5;

        /* Subtle green halo + crisp live dot */
        CGContextSetRGBFillColor(ctx, 0.188, 0.820, 0.345, 0.24);
        CGContextFillEllipseInRect(ctx, CGRectMake(startX - 4.0, centerY - dotD * 0.5 - 4.0, dotD + 8.0, dotD + 8.0));
        CGContextSetRGBFillColor(ctx, 0.188, 0.820, 0.345, 1.0);
        CGContextFillEllipseInRect(ctx, CGRectMake(startX, centerY - dotD * 0.5, dotD, dotD));

        CGContextSetTextMatrix(ctx, CGAffineTransformIdentity);
        CGContextSetTextPosition(ctx, startX + dotD + dotGap, centerY - f.capHeight * 0.5);
        CTLineDraw(line, ctx);
        CFRelease(line);
    }

    /* Row 3: Live monospace background ticker ("✓ job #06 running in background") */
    if (detail.length > 0) {
        NSColor *green = [NSColor colorWithSRGBRed:0.62 green:0.81 blue:0.42 alpha:0.95];
        NSColor *muted = [NSColor colorWithWhite:0.78 alpha:0.86];
        NSMutableAttributedString *as = [[NSMutableAttributedString alloc] init];
        NSFont *mf = [NSFont monospacedSystemFontOfSize:15.0 weight:NSFontWeightRegular];
        if ([detail hasPrefix:@"✓ "]) {
            [as appendAttributedString:[[NSAttributedString alloc] initWithString:@"✓ " attributes:@{
                NSFontAttributeName: mf,
                NSForegroundColorAttributeName: green,
            }]];
            [as appendAttributedString:[[NSAttributedString alloc] initWithString:[detail substringFromIndex:2] attributes:@{
                NSFontAttributeName: mf,
                NSForegroundColorAttributeName: muted,
            }]];
        } else {
            [as appendAttributedString:[[NSAttributedString alloc] initWithString:detail attributes:@{
                NSFontAttributeName: mf,
                NSForegroundColorAttributeName: muted,
            }]];
        }
        CTLineRef line = CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)as);
        double w = CTLineGetTypographicBounds(line, NULL, NULL, NULL);
        CGFloat y = cardY + 30.0 - mf.capHeight * 0.5;
        CGContextSetTextMatrix(ctx, CGAffineTransformIdentity);
        CGContextSetTextPosition(ctx, cardX + (cardW - w) * 0.5, y);
        CTLineDraw(line, ctx);
        CFRelease(line);
    }

    CGContextRestoreGState(ctx);
}

static void
draw_window_transition(CGContextRef ctx, CGImageRef fromImg, CGImageRef toImg,
                       CGRect drawRect, NSString *transition, double rawT)
{
    if (fromImg == NULL || transition == nil || transition.length == 0) {
        CGContextDrawImage(ctx, drawRect, toImg);
        return;
    }

    if ([transition isEqualToString:@"crossfade"]) {
        double p = ease_in_out(rawT);
        CGContextDrawImage(ctx, drawRect, fromImg);
        CGContextSaveGState(ctx);
        CGContextSetAlpha(ctx, p);
        CGContextDrawImage(ctx, drawRect, toImg);
        CGContextRestoreGState(ctx);
        return;
    }

    /* Flush edge-to-edge 1:1 window transition (2x Retina: 38pt titlebar = 76px) */
    const double scale = (double)WIDTH / 1152.0;
    const CGFloat titleH = 38.0 * scale;
    const CGFloat contentTop = CGRectGetMaxY(drawRect) - titleH;
    const CGFloat contentY = CGRectGetMinY(drawRect);
    const CGFloat contentH = drawRect.size.height - titleH;

    CGContextSaveGState(ctx);
    CGContextClipToRect(ctx, drawRect);

    /* Base: draw previous window (titlebar + existing panes) */
    CGContextDrawImage(ctx, drawRect, fromImg);

    double p = shoe_split_ease(rawT);

    if ([transition isEqualToString:@"splitRight"]) {
        /* Divider glides smoothly from right edge (1.0) to center (0.5).
         * Left of divX stays fromImg (full-width single pane, zero ghosting);
         * right of divX slides the new right pane cleanly in from the right edge. */
        const CGFloat divX = CGRectGetMinX(drawRect) + drawRect.size.width * (1.0 - 0.5 * p);
        const CGFloat rightW = CGRectGetMaxX(drawRect) - divX;

        if (rightW > 0.5) {
            CGContextSaveGState(ctx);
            CGContextClipToRect(ctx, CGRectMake(divX, contentY, rightW, contentH));
            CGContextSetRGBFillColor(ctx, 0.039, 0.039, 0.039, 1.0);
            CGContextFillRect(ctx, CGRectMake(divX, contentY, rightW, contentH));
            CGContextSetAlpha(ctx, 0.35 + 0.65 * p);
            CGFloat shiftX = divX - (CGRectGetMinX(drawRect) + drawRect.size.width * 0.5);
            CGRect shifted = CGRectOffset(drawRect, shiftX, 0);
            CGContextDrawImage(ctx, shifted, toImg);
            CGContextRestoreGState(ctx);
        }

        /* Crisp gliding vertical divider line */
        CGContextSetRGBFillColor(ctx, 1.0, 1.0, 1.0, 0.16);
        CGContextFillRect(ctx, CGRectMake(divX - 1.0, contentY, 2.0, contentH));
    } else if ([transition isEqualToString:@"splitDownRight"]) {
        /* Right half only: horizontal divider glides smoothly up from bottom (0.0) to middle (0.5).
         * Above divY stays fromImg (full-height right pane, zero ghosting);
         * below divY slides the new bottom-right pane cleanly up from the bottom edge. */
        const CGFloat halfX = CGRectGetMinX(drawRect) + drawRect.size.width * 0.5;
        const CGFloat halfW = drawRect.size.width * 0.5;
        const CGFloat divY = contentY + contentH * (0.5 * p);
        const CGFloat bottomH = divY - contentY;

        if (bottomH > 0.5) {
            CGContextSaveGState(ctx);
            CGContextClipToRect(ctx, CGRectMake(halfX, contentY, halfW, bottomH));
            CGContextSetRGBFillColor(ctx, 0.039, 0.039, 0.039, 1.0);
            CGContextFillRect(ctx, CGRectMake(halfX, contentY, halfW, bottomH));
            CGContextSetAlpha(ctx, 0.35 + 0.65 * p);
            CGFloat shiftY = divY - (contentY + contentH * 0.5);
            CGRect shifted = CGRectOffset(drawRect, 0, shiftY);
            CGContextDrawImage(ctx, shifted, toImg);
            CGContextRestoreGState(ctx);
        }

        /* Crisp gliding horizontal divider line */
        CGContextSetRGBFillColor(ctx, 1.0, 1.0, 1.0, 0.16);
        CGContextFillRect(ctx, CGRectMake(halfX, divY - 1.0, halfW, 2.0));
    } else {
        CGContextDrawImage(ctx, drawRect, toImg);
    }

    CGContextRestoreGState(ctx);
}

static void
render_frame(CGContextRef ctx, CGColorSpaceRef cs, CGImageRef img,
             CGImageRef fromImg, NSString *transition, double rawT,
             double winAlpha, double zoom, double focusX, double focusY,
             NSString *caption, NSArray<NSString *> *keys, double capAlpha,
             NSDictionary *overlay, double overlayAlpha)
{
    draw_backdrop(ctx, cs);

    if (img != NULL && winAlpha > 0.005) {
        const double imgW = (double)CGImageGetWidth(img);
        const double imgH = (double)CGImageGetHeight(img);

        /* Edge-to-edge 1:1 unscaled fit inside 1920x1080 (when captured at 960x540@2x = 1920x1080) */
        const double baseScale = fmin((double)WIDTH / imgW, (double)HEIGHT / imgH);
        const double baseW = imgW * baseScale;
        const double baseH = imgH * baseScale;
        const double baseX = (WIDTH - baseW) * 0.5;
        const double baseY = (HEIGHT - baseH) * 0.5;

        const double w = baseW * zoom;
        const double h = baseH * zoom;
        const double anchorX = baseX + baseW * focusX;
        const double anchorY = baseY + baseH * (1.0 - focusY);
        const double panLin = fmin(1.0, fmax(0.0, (zoom - 1.0) / 0.12));
        const double panSmooth = panLin * panLin * (3.0 - 2.0 * panLin);
        const double targetX = lerp(anchorX, WIDTH * 0.5, 0.45 * panSmooth);
        const double targetY = lerp(anchorY, HEIGHT * 0.55, 0.45 * panSmooth);
        const double drawX = targetX - w * focusX;
        const double drawY = targetY - h * (1.0 - focusY);
        const CGRect drawRect = CGRectMake(drawX, drawY, w, h);

        CGContextSaveGState(ctx);
        CGContextSetAlpha(ctx, winAlpha);
        CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
        if (fromImg != NULL && transition != nil && transition.length > 0) {
            draw_window_transition(ctx, fromImg, img, drawRect, transition, rawT);
        } else if (zoom < 0.999) {
            /* Gentle macOS window corners + subtle rim while quitting/reopening over wallpaper */
            CGFloat cr = 22.0;
            CGPathRef wp = CGPathCreateWithRoundedRect(drawRect, cr, cr, NULL);
            CGContextAddPath(ctx, wp);
            CGContextClip(ctx);
            CGContextDrawImage(ctx, drawRect, img);
            CGContextSetRGBStrokeColor(ctx, 1.0, 1.0, 1.0, 0.14);
            CGContextSetLineWidth(ctx, 2.0);
            CGContextAddPath(ctx, wp);
            CGContextStrokePath(ctx);
            CGPathRelease(wp);
        } else {
            CGContextDrawImage(ctx, drawRect, img);
        }
        CGContextRestoreGState(ctx);
    }

    draw_detached_card(ctx, overlay, overlayAlpha);
    draw_caption_pill(ctx, caption, keys, capAlpha);
}

int
main(int argc, const char **argv)
{
    @autoreleasepool {
        if (argc < 2) {
            fprintf(stderr, "usage: capture-compose <storyboard.json> [--size WxH] [--bg <img_path>] [--poster <out.png> <seg> <t>]\n");
            return 2;
        }

        NSString *jsonPath = @(argv[1]);
        NSString *posterPath = nil;
        NSInteger posterSeg = -1;
        double posterT = 1.0;
        for (int i = 2; i < argc; i++) {
            if (strcmp(argv[i], "--size") == 0 && i + 1 < argc) {
                int w = 0, h = 0;
                if (sscanf(argv[++i], "%dx%d", &w, &h) == 2 && w > 0 && h > 0) {
                    WIDTH = w;
                    HEIGHT = h;
                }
            } else if (strcmp(argv[i], "--bg") == 0 && i + 1 < argc) {
                BG_IMAGE = load_image_file(@(argv[++i]));
            } else if (strcmp(argv[i], "--poster") == 0 && i + 3 < argc) {
                posterPath = @(argv[++i]);
                posterSeg = atoi(argv[++i]);
                posterT = atof(argv[++i]);
            }
        }
        NSData *jsonData = [NSData dataWithContentsOfFile:jsonPath];
        if (jsonData == nil) {
            fprintf(stderr, "capture-compose: cannot read %s\n", argv[1]);
            return 1;
        }

        NSError *err = nil;
        NSArray<NSDictionary *> *segments = [NSJSONSerialization JSONObjectWithData:jsonData
                                                                            options:0
                                                                              error:&err];
        if (![segments isKindOfClass:[NSArray class]]) {
            fprintf(stderr, "capture-compose: invalid JSON: %s\n", err.localizedDescription.UTF8String);
            return 1;
        }

        CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        const size_t stride = (size_t)WIDTH * 4;
        void *buf = calloc((size_t)HEIGHT, stride);
        CGContextRef ctx = CGBitmapContextCreate(
            buf, (size_t)WIDTH, (size_t)HEIGHT, 8, stride, cs,
            (CGBitmapInfo)kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);

        NSMutableDictionary<NSString *, id> *cache = [NSMutableDictionary dictionary];

        /* Optional poster mode: render one single frame to PNG */
        if (posterPath != nil) {
            NSInteger segIdx = posterSeg;
            double t = posterT;
            if (segIdx < 0 || segIdx >= (NSInteger)segments.count) {
                fprintf(stderr, "capture-compose: poster segment %ld out of range\n", (long)segIdx);
                return 1;
            }
            NSDictionary *seg = segments[(NSUInteger)segIdx];
            double et = ease_in_out(t);
            CGImageRef img = load_png(seg[@"image"], cache);
            CGImageRef fromImg = load_png(seg[@"fromImage"], cache);
            NSString *transition = [seg[@"transition"] isKindOfClass:[NSString class]] ? seg[@"transition"] : nil;
            double z0 = seg[@"zoom0"] ? [seg[@"zoom0"] doubleValue] : 1.0;
            double z1 = seg[@"zoom1"] ? [seg[@"zoom1"] doubleValue] : z0;
            double fx = seg[@"focusX"] ? [seg[@"focusX"] doubleValue] : 0.5;
            double fy = seg[@"focusY"] ? [seg[@"focusY"] doubleValue] : 0.5;
            double a0 = seg[@"alpha0"] ? [seg[@"alpha0"] doubleValue] : 1.0;
            double a1 = seg[@"alpha1"] ? [seg[@"alpha1"] doubleValue] : a0;
            render_frame(ctx, cs, img, NULL, nil, 1.0, lerp(a0, a1, et), lerp(z0, z1, et), fx, fy,
                         seg[@"caption"], seg[@"keys"], 1.0, nil, 0.0);
            CGImageRef cg = CGBitmapContextCreateImage(ctx);
            NSBitmapImageRep *rep = [[NSBitmapImageRep alloc] initWithCGImage:cg];
            NSData *png = [rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
            [png writeToFile:posterPath atomically:YES];
            CGImageRelease(cg);
            CGContextRelease(ctx);
            free(buf);
            CGColorSpaceRelease(cs);
            return 0;
        }

        const size_t frameBytes = (size_t)HEIGHT * stride;
        for (NSDictionary *seg in segments) {
            NSInteger frames = [seg[@"frames"] integerValue];
            if (frames <= 0)
                continue;
            CGImageRef img = load_png(seg[@"image"], cache);
            CGImageRef fromImg = load_png(seg[@"fromImage"], cache);
            NSString *transition = [seg[@"transition"] isKindOfClass:[NSString class]] ? seg[@"transition"] : nil;
            double z0 = seg[@"zoom0"] ? [seg[@"zoom0"] doubleValue] : 1.0;
            double z1 = seg[@"zoom1"] ? [seg[@"zoom1"] doubleValue] : z0;
            double fx0 = seg[@"focusX0"] ? [seg[@"focusX0"] doubleValue]
                       : (seg[@"focusX"] ? [seg[@"focusX"] doubleValue] : 0.5);
            double fx1 = seg[@"focusX1"] ? [seg[@"focusX1"] doubleValue] : fx0;
            double fy0 = seg[@"focusY0"] ? [seg[@"focusY0"] doubleValue]
                       : (seg[@"focusY"] ? [seg[@"focusY"] doubleValue] : 0.5);
            double fy1 = seg[@"focusY1"] ? [seg[@"focusY1"] doubleValue] : fy0;
            double a0 = seg[@"alpha0"] ? [seg[@"alpha0"] doubleValue] : 1.0;
            double a1 = seg[@"alpha1"] ? [seg[@"alpha1"] doubleValue] : a0;
            NSString *caption = [seg[@"caption"] isKindOfClass:[NSString class]] ? seg[@"caption"] : nil;
            NSArray<NSString *> *keys = [seg[@"keys"] isKindOfClass:[NSArray class]] ? seg[@"keys"] : nil;
            double ca0 = seg[@"capAlpha0"] ? [seg[@"capAlpha0"] doubleValue] : 1.0;
            double ca1 = seg[@"capAlpha1"] ? [seg[@"capAlpha1"] doubleValue] : ca0;
            NSDictionary *overlay = [seg[@"overlay"] isKindOfClass:[NSDictionary class]] ? seg[@"overlay"] : nil;
            double oa0 = overlay && overlay[@"alpha0"] ? [overlay[@"alpha0"] doubleValue] : 1.0;
            double oa1 = overlay && overlay[@"alpha1"] ? [overlay[@"alpha1"] doubleValue] : oa0;

            for (NSInteger f = 0; f < frames; f++) {
                double t = frames > 1 ? (double)f / (double)(frames - 1) : 1.0;
                double et = ease_in_out(t);
                render_frame(
                    ctx, cs, img,
                    fromImg, transition, t,
                    lerp(a0, a1, et),
                    lerp(z0, z1, et),
                    lerp(fx0, fx1, et),
                    lerp(fy0, fy1, et),
                    caption, keys,
                    lerp(ca0, ca1, et),
                    overlay,
                    lerp(oa0, oa1, et));
                if (fwrite(buf, 1, frameBytes, stdout) != frameBytes) {
                    fprintf(stderr, "capture-compose: stdout write failed\n");
                    return 1;
                }
            }
        }

        fflush(stdout);
        CGContextRelease(ctx);
        free(buf);
        CGColorSpaceRelease(cs);
    }
    return 0;
}

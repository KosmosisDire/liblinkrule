// The same as skia.steps, by hand: a picture on the processor alone, with a gradient, paths, a clip and matrices; objects that Skia counts the references
// of, and two classes of our own, one that Skia draws and one that gets its PNG file.
#include <cstdio>
#include <cstring>
#include <optional>
#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkData.h"
#include "include/core/SkDrawable.h"
#include "include/core/SkImage.h"
#include "include/core/SkMilestone.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkPicture.h"
#include "include/core/SkRRect.h"
#include "include/core/SkStream.h"
#include "include/core/SkString.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkGradient.h"
#include "include/encode/SkPngEncoder.h"
#include "include/pathops/SkPathOps.h"

static void print(long long n) { std::printf("%lld\n", n); }
static void bits(float f) {
    unsigned n;
    std::memcpy(&n, &f, sizeof n);
    std::printf("%016llx\n", static_cast<unsigned long long>(n));
}
static void bits(const SkRect& r) {
    bits(r.fLeft);
    bits(r.fTop);
    bits(r.fRight);
    bits(r.fBottom);
}
static long long sum(const void* from, int count) {
    long long all = 0;
    for (int i = 0; i < count; ++i) {
        int one;
        std::memcpy(&one, static_cast<const char*>(from) + 4 * i, 4);
        all += one;
    }
    return all;
}

struct Badge : SkDrawable {
    SkRect onGetBounds() override { return SkRect::MakeLTRB(1, 2, 9.5f, 7); }
    void onDraw(SkCanvas* canvas) override {
        print(canvas->getSaveCount());
        canvas->drawRect(SkRect::MakeLTRB(1, 2, 9.5f, 7), ink);
    }
    SkPaint ink;
};

struct File : SkWStream {
    bool write(const void* from, size_t size) override {
        std::memcpy(all + count, from, size);
        count += size;
        return true;
    }
    size_t bytesWritten() const override { return count; }
    size_t count = 0;
    char all[16384] = {};
};

int main() {
    SkString title("Skia");
    title.appendS32(SK_MILESTONE);
    title.appendf(" draws %s %d x %d, %.2f", "a picture of", 24, 16, 0.5);
    print(title.size());
    std::printf("%s\n", title.c_str());
    SkString other(title); // both have the same text until one is changed
    print(other.c_str() == title.c_str());
    other.insert(0, "> ");
    print(other.equals(title));
    std::printf("%s\n", other.c_str());

    sk_sp<SkSurface> surface = SkSurfaces::Raster(SkImageInfo::Make(24, 16, kRGBA_8888_SkColorType, kPremul_SkAlphaType), 0, nullptr);
    SkCanvas* const canvas = surface->getCanvas();
    canvas->clear(SK_ColorWHITE);

    // A shader, which the paint holds as well as we do.
    const SkColor4f colors[] = {{1, 0.25f, 0, 1}, {0, 0.5f, 1, 0.75f}};
    const SkPoint ends[] = {{2, 1}, {20, 13}};
    sk_sp<SkShader> shader = SkShaders::LinearGradient(ends, SkGradient(SkGradient::Colors({colors, 2}, SkTileMode::kMirror, nullptr), {}), nullptr);
    print(shader->unique());
    {
        SkPaint paint;
        paint.setAntiAlias(true);
        paint.setShader(shader);
        print(shader->unique());
        print(paint.getShader() == shader.get());

        SkPathBuilder builder;
        builder.moveTo(3, 2).lineTo(SkPoint::Make(19.5f, 4)).cubicTo(22, 9, 15, 15, 10.25f, 12).close();
        const SkPath shape = builder.detach(nullptr);
        print(builder.isEmpty());
        print(shape.countPoints());
        bits(shape.getBounds());
        print(canvas->save());
        canvas->translate(1.5f, -0.5f);
        canvas->rotate(5);
        canvas->clipRect(SkRect::MakeLTRB(2, 1, 17.5f, 14), SkClipOp::kIntersect, true);
        canvas->drawPath(shape, paint);
        canvas->restore();
        print(canvas->getSaveCount());

        const SkMatrix turned = SkMatrix::RotateDeg(30);
        SkRect box;
        print(turned.mapRect(&box, shape.getBounds()));
        bits(box);

        const SkPath circle = SkPath::Circle(14, 8, 5, SkPathDirection::kCW);
        const std::optional<SkPath> both = Op(shape, circle, kIntersect_SkPathOp);
        print(both.has_value());
        print(both.value().countVerbs());
        bits(both.value().getBounds());
        SkPaint line;
        line.setAntiAlias(true);
        line.setStyle(SkPaint::kStroke_Style);
        line.setStrokeWidth(1.5f);
        line.setColor(0xff204080);
        canvas->drawPath(both.value(), line);
    }
    print(shader->unique()); // the paint is gone

    // Pixels of ours: Skia says when nobody needs them any more.
    static const unsigned pixels[] = {0xff0000ff, 0xff00ff00, 0xffff0000, 0x80808080};
    int given = 7;
    sk_sp<SkData> data = SkData::MakeWithProc(pixels, sizeof pixels, [](const void* gone, void* context) {
        print(gone == pixels);
        print(*static_cast<int*>(context));
    }, &given);
    print(data->unique());
    print(SkImages::RasterFromData(SkImageInfo::Make(2, 2, kRGBA_8888_SkColorType, kPremul_SkAlphaType), data, 1) == nullptr); // rows of one byte: it takes the data and does not use it
    print(data->unique());
    sk_sp<SkImage> tile = SkImages::RasterFromData(SkImageInfo::Make(2, 2, kRGBA_8888_SkColorType, kPremul_SkAlphaType), data, 8);
    print(data->unique());
    data.reset();
    given = 8;
    canvas->drawImage(tile.get(), 19, 11, SkSamplingOptions(), nullptr);
    print(tile->width());
    tile.reset();
    print(given);

    {
        Badge badge;
        badge.ink.setColor(0x8000a000);
        bits(badge.getBounds());
        canvas->drawDrawable(&badge, nullptr);
        const SkMatrix moved = SkMatrix::Translate(9, 5);
        canvas->drawDrawable(&badge, &moved);
        sk_sp<SkPicture> picture = badge.makePictureSnapshot();
        bits(picture->cullRect());
        canvas->drawPicture(picture.get(), nullptr, nullptr);
    }

    sk_sp<SkImage> image = surface->makeImageSnapshot();
    print(image->height());
    SkPixmap seen;
    print(image->peekPixels(&seen));
    print(seen.rowBytes());
    print(sum(seen.addr(), 24 * 16));
    print(seen.getColor(12, 8));
    File file;
    print(SkPngEncoder::Encode(&file, seen, SkPngEncoder::Options()));
    print(file.bytesWritten());
    print(sum(file.all, 64));
    std::printf("%.3s\n", file.all + 1);
}

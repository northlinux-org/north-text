#include "nt_outline.h"

#include "include/core/SkFont.h"
#include "include/core/SkFontArguments.h"
#include "include/core/SkFontMgr.h"
#include "include/core/SkFontTypes.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkPathMeasure.h"
#include "include/core/SkTypeface.h"
#include "include/ports/SkTypeface_win.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <memory>
#include <string_view>
#include <vector>

static SkPoint point(nt_point_26d6 p) { return {p.x / 64.0f, p.y / 64.0f}; }

static SkPath make_path(const nt_path &path)
{
    SkPathBuilder builder;
    const nt_point_26d6 *p = path.points;
    for (size_t i = 0; i < path.verb_count; ++i) {
        switch (path.verbs[i]) {
        case NT_PATH_MOVE:
            builder.moveTo(point(*p++));
            break;
        case NT_PATH_LINE:
            builder.lineTo(point(*p++));
            break;
        case NT_PATH_QUAD:
            builder.quadTo(point(p[0]), point(p[1]));
            p += 2;
            break;
        case NT_PATH_CUBIC:
            builder.cubicTo(point(p[0]), point(p[1]), point(p[2]));
            p += 3;
            break;
        case NT_PATH_CLOSE:
            builder.close();
            break;
        }
    }
    return builder.detach();
}

static bool parse_coordinate(std::string_view arg, nt_variation_coord &coord)
{
    if (arg.size() < 6 || arg[4] != '=')
        return false;
    char *end;
    const char *number = arg.data() + 5;
    double value = std::strtod(number, &end);
    if (end == number || *end || !std::isfinite(value) || value < -32768 || value > 32767)
        return false;
    coord = {NT_TAG(arg[0], arg[1], arg[2], arg[3]), (int32_t)std::lround(value * 65536)};
    return true;
}

static void print_path(FILE *file, const SkPath &path, uint32_t cp)
{
    SkPath::RawIter it(path);
    SkPoint p[4];
    for (auto verb = it.next(p); verb != SkPath::kDone_Verb; verb = it.next(p)) {
        static constexpr std::array<char, 6> names{'M', 'L', 'Q', 'K', 'C', 'Z'};
        static constexpr std::array<unsigned, 6> counts{1, 2, 3, 3, 4, 0};
        const unsigned start = verb == SkPath::kMove_Verb ? 0 : 1;
        std::fprintf(file, "U+%04X %c", cp, names[verb]);
        for (unsigned i = start; i < counts[verb]; ++i)
            std::fprintf(file, " %.4f %.4f", p[i].x(), p[i].y());
        if (verb == SkPath::kConic_Verb)
            std::fprintf(file, " %.4f", it.conicWeight());
        std::fputc('\n', file);
    }
}

static std::vector<SkPoint> sample_path(const SkPath &path)
{
    SkPathMeasure measure(path, true, 8);
    std::vector<SkPoint> points;
    do {
        float length = measure.getLength();
        if (length <= 0)
            continue;
        unsigned steps = static_cast<unsigned>(std::ceil(length / 0.04f));
        for (unsigned i = 0; i <= steps; ++i) {
            SkPoint position;
            if (measure.getPosTan(length * i / steps, &position, nullptr))
                points.push_back(position);
        }
    } while (measure.nextContour());
    return points;
}

static float max_sample_distance(const std::vector<SkPoint> &from, const std::vector<SkPoint> &to)
{
    float maximum = 0;
    for (SkPoint a : from) {
        float nearest = std::numeric_limits<float>::infinity();
        for (SkPoint b : to) {
            float dx = a.x() - b.x();
            float dy = a.y() - b.y();
            nearest = std::min(nearest, dx * dx + dy * dy);
        }
        maximum = std::max(maximum, nearest);
    }
    return std::sqrt(maximum);
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        std::fputs("usage: dump_skia_outlines font reference-font|- [tag=value ... "
                   "| @instance]\n",
                   stderr);
        return 2;
    }
    nt_error error{};
    nt_font *loaded;
    if (nt_font_from_file(nullptr, argv[1], &loaded, &error) != NT_OK) {
        std::fprintf(stderr, "%s\n", error.message);
        return 2;
    }
    const std::unique_ptr<nt_font, decltype(&nt_font_release)> font(loaded, nt_font_release);
    nt_font_face *opened;
    if (nt_font_face_create(font.get(), 0, &opened, &error) != NT_OK) {
        std::fprintf(stderr, "%s\n", error.message);
        return 2;
    }
    const std::unique_ptr<nt_font_face, decltype(&nt_font_face_release)> face(opened,
                                                                              nt_font_face_release);
    nt_font_instance_desc desc = nt_font_instance_desc_default();
    desc.optical_sizing = NT_OPTICAL_SIZING_NONE;
    std::vector<nt_variation_coord> coords;
    if (argc == 4 && argv[3][0] == '@') {
        char *end;
        const char *number = argv[3] + 1;
        unsigned long index = std::strtoul(number, &end, 10);
        if (end == number || *end || index >= nt_font_face_named_instance_count(face.get()))
            return 2;
        coords.resize(nt_font_face_axis_count(face.get()));
        size_t count;
        if (nt_font_face_named_instance_at(face.get(), index, nullptr, coords.data(), coords.size(),
                                           &count) != NT_OK)
            return 2;
        desc.named_instance_index = (uint32_t)index;
    } else {
        for (int i = 3; i < argc; ++i) {
            nt_variation_coord coord;
            if (!parse_coordinate(argv[i], coord))
                return 2;
            coords.push_back(coord);
        }
        desc.coords = coords.data();
        desc.coord_count = coords.size();
    }
    nt_font_instance *created;
    if (nt_font_instance_create(face.get(), &desc, &created, &error) != NT_OK) {
        std::fprintf(stderr, "%s\n", error.message);
        return 2;
    }
    const std::unique_ptr<nt_font_instance, decltype(&nt_font_instance_release)> instance(
        created, nt_font_instance_release);

    auto manager = SkFontMgr_New_DirectWrite();
    auto typeface = manager->makeFromFile(std::string_view(argv[2]) == "-" ? argv[1] : argv[2]);
    if (!typeface) {
        std::fputs("Skia could not open the reference font\n", stderr);
        return 2;
    }
    if (!coords.empty()) {
        std::vector<SkFontArguments::VariationPosition::Coordinate> position;
        for (auto coord : coords)
            position.push_back({coord.tag, coord.value_16d16 / 65536.0f});
        typeface = typeface->makeClone(
            SkFontArguments().setVariationDesignPosition({position.data(), (int)position.size()}));
        if (!typeface) {
            std::fputs("Skia could not set the reference coordinates\n", stderr);
            return 2;
        }
    }
    SkFont ref(typeface, desc.size_16d16 / 65536.0f);
    ref.setHinting(SkFontHinting::kNone);
    ref.setLinearMetrics(true);
    ref.setSubpixel(true);

    constexpr std::array<uint32_t, 7> samples{' ', 'A', 'H', 'g', 'm', 0x00E9, 0x03A9};
    std::vector<uint64_t> memory(16384);
    nt_scratch scratch{memory.data(), memory.size() * sizeof(uint64_t)};
    bool differences = false;
    for (uint32_t cp : samples) {
        uint32_t glyph = nt_font_face_map_codepoint(face.get(), cp);
        SkGlyphID reference_glyph = ref.unicharToGlyph((SkUnichar)cp);
        if (glyph != reference_glyph) {
            std::fprintf(stderr, "U+%04X glyph mismatch (%u, %u)\n", cp, glyph, reference_glyph);
            differences = true;
            continue;
        }
        if (!glyph)
            continue;
        nt_path extracted{};
        nt_glyph_outline_metrics metrics;
        if (nt_outline_extract_path(instance.get(), glyph, NT_OUTLINE_FLAG_Y_DOWN, scratch,
                                    &extracted, &metrics, &error) != NT_OK) {
            std::fprintf(stderr, "U+%04X %s\n", cp, error.message);
            return 2;
        }
        SkPath actual = make_path(extracted);
        nt_path_destroy(&extracted);
        SkPath expected = ref.getPath(reference_glyph).value_or(SkPath());
        SkRect a = actual.computeTightBounds();
        SkRect b = expected.computeTightBounds();
        float advance = ref.getWidth(reference_glyph);
        float advance_error = std::abs(advance - metrics.h_advance / 64.0f);
        float edge_error =
            std::max({std::abs(a.left() - b.left()), std::abs(a.top() - b.top()),
                      std::abs(a.right() - b.right()), std::abs(a.bottom() - b.bottom())});
        auto actual_samples = sample_path(actual);
        auto expected_samples = sample_path(expected);
        float path_error = std::max(max_sample_distance(actual_samples, expected_samples),
                                    max_sample_distance(expected_samples, actual_samples));
        if (advance_error > 0.016f || edge_error > 0.032f || path_error > 0.05f ||
            actual.isEmpty() != expected.isEmpty()) {
            std::fprintf(stderr,
                         "U+%04X advance delta %.4f px, bounds delta %.4f px, path delta %.4f px\n",
                         cp, advance_error, edge_error, path_error);
            print_path(stderr, actual, cp);
            differences = true;
        }
        std::printf("U+%04X glyph %u advance %.4f bounds %.4f %.4f %.4f %.4f\n", cp, glyph, advance,
                    b.left(), b.top(), b.right(), b.bottom());
        print_path(stdout, expected, cp);
    }
    return differences ? 1 : 0;
}

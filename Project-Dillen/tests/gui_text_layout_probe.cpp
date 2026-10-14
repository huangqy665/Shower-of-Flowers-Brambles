// Text, placed -- and the style table that says which face to place it in.
//
// Two things are gated here and they are easy to conflate:
//
//   * `bitmapfonts`, the corpus's own table mapping the name a widget writes
//     to the face that is actually baked. A widget says `font =
//     "Arial12_black"` and no such file exists; the table declares it as the
//     face `Arial14chi` drawn in black. The D3D9 host never parsed this --
//     it rasterised every string with GDI+ and a system font -- so it arrived
//     with the interpreter unparsed and unused.
//
//   * the placement itself: pen advance, baseline, alignment. All arithmetic,
//     all invisible in a screenshot when slightly wrong. A baseline computed
//     from the string instead of from the face makes two captions in the same
//     row sit at different heights only when one of them happens to have no
//     tall letters.
//
// The face here is synthetic and monospace, so every expected position is
// arithmetic this file states. Driving it with a real corpus font would test
// the font more than the layout.
//
// Links only dillen::presentation::gui.
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <string>
#include <unordered_map>
#include <vector>

#include "gui_interpreter.hpp"
#include "gui_text_layout.hpp"

namespace
{
namespace fs = std::filesystem;
using namespace dillen::presentation;

int failures = 0;

void Check(bool condition, const std::string& what)
{
    if (!condition)
    {
        std::cerr << "gui text layout: " << what << '\n';
        ++failures;
    }
}

// A monospace face: every glyph 6 wide, 8 tall, advance 10, bearingX 1,
// bearingY 7. Line height 16, ascender 12.
constexpr int kAdvance = 10;
constexpr int kGlyphWidth = 6;
constexpr int kGlyphHeight = 8;
constexpr int kBearingX = 1;
constexpr int kBearingY = 7;
constexpr int kLineHeight = 16;
constexpr int kAscender = 12;

std::unordered_map<char32_t, gui::GuiGlyphBox>& Face()
{
    static std::unordered_map<char32_t, gui::GuiGlyphBox> face = []
    {
        std::unordered_map<char32_t, gui::GuiGlyphBox> built;
        // 'A' and 'B' at distinct places on the page, plus a Han character to
        // check the UTF-8 path. 'C' is deliberately ABSENT.
        int column = 0;
        for (const char32_t codepoint : {U'A', U'B', U'国'})
        {
            gui::GuiGlyphBox glyph;
            glyph.atlasX = static_cast<std::uint16_t>(column * 16);
            glyph.atlasY = 32;
            glyph.width = kGlyphWidth;
            glyph.height = kGlyphHeight;
            glyph.bearingX = kBearingX;
            glyph.bearingY = kBearingY;
            glyph.advance = kAdvance;
            built[codepoint] = glyph;
            ++column;
        }
        return built;
    }();
    return face;
}

std::string Show(const gui::GuiRect& rect)
{
    return "(" + std::to_string(rect.x) + "," + std::to_string(rect.y) + " "
        + std::to_string(rect.width) + "x" + std::to_string(rect.height) + ")";
}

}

int main()
{
    const fs::path fixtures =
        fs::path("Project-Dillen") / "tests" / "fixtures" / "presentation_gui";
    if (!fs::is_regular_file(fixtures / "text.gui"))
    {
        std::cerr << "gui text layout: cannot find " << fixtures.string()
                  << " -- run from the repository root\n";
        return 1;
    }

    // --- UTF-8, before anything depends on it ------------------------------
    {
        struct Case
        {
            const char* text;
            char32_t expected;
            std::size_t consumed;
        };
        const Case cases[] = {
            {"A", U'A', 1},
            {"\xC2\xA9", 0x00A9, 2},
            {"\xE5\x9B\xBD", 0x56FD, 3},
            {"\xF0\x9F\x97\xBA", 0x1F5FA, 4},
            // Malformed input costs one replacement and ONE byte. Zero would
            // hang the layout loop on a bad string.
            {"\x80", 0xFFFD, 1},
            {"\xE5\x9B", 0xFFFD, 1},
            {"\xE5\x41\x42", 0xFFFD, 1}
        };
        for (const Case& entry : cases)
        {
            const std::string text = entry.text;
            std::size_t cursor = 0;
            const char32_t got = gui::DecodeGuiUtf8(text, cursor);
            Check(got == entry.expected && cursor == entry.consumed,
                "decoding gave U+"
                    + std::to_string(static_cast<std::uint32_t>(got))
                    + " after " + std::to_string(cursor) + " bytes");
        }
    }

    gui::GuiInterpreter interpreter;
    std::string error;
    if (!interpreter.LoadFile(fixtures / "probe.gfx", error)
        || !interpreter.LoadFile(fixtures / "text.gui", error))
    {
        std::cerr << "gui text layout: the fixture was refused: " << error
                  << '\n';
        return 2;
    }
    for (const std::string& diagnostic : interpreter.LoadDiagnostics())
    {
        std::cerr << "gui text layout: load diagnostic: " << diagnostic << '\n';
        ++failures;
    }

    // --- the style table ---------------------------------------------------
    {
        Check(interpreter.BitmapFonts().size() == 2u,
            "the fixture declares 2 bitmapfonts, the interpreter found "
                + std::to_string(interpreter.BitmapFonts().size()));
        const gui::BitmapFontResource* styled =
            interpreter.FindBitmapFont("probe_black");
        Check(styled != nullptr, "the style 'probe_black' was not parsed");
        if (styled != nullptr)
        {
            Check(styled->fontName == "probe_face",
                "the style resolves to face '" + styled->fontName
                    + "', expected probe_face -- the indirection is the whole "
                      "point of this table");
            // 0xff204060 is AARRGGBB: opaque, r=0x20, g=0x40, b=0x60.
            Check(styled->color.a > 0.99f,
                "the declared alpha did not survive");
            Check(styled->color.r > 0.12f && styled->color.r < 0.13f
                    && styled->color.g > 0.25f && styled->color.g < 0.26f
                    && styled->color.b > 0.37f && styled->color.b < 0.38f,
                "the packed 0xAARRGGBB colour unpacked wrong -- got r="
                    + std::to_string(styled->color.r) + " g="
                    + std::to_string(styled->color.g) + " b="
                    + std::to_string(styled->color.b));
            Check(styled->colorOverrides.size() == 2u,
                "the colour override table has "
                    + std::to_string(styled->colorOverrides.size())
                    + " entries, expected 2");
            const auto white = styled->colorOverrides.find('W');
            Check(white != styled->colorOverrides.end()
                    && white->second.r > 0.99f
                    && white->second.g > 0.99f,
                "the 'W' override is not white");
        }
        Check(interpreter.FindBitmapFont("not_declared") == nullptr,
            "an undeclared style resolved to something");
    }

    // --- placement ---------------------------------------------------------
    gui::GuiFontSource source;
    std::vector<std::string> facesAsked;
    source.face = [&](std::string_view style, std::string& face,
        gui::GuiFontFace& metrics)
    {
        facesAsked.emplace_back(style);
        if (style != "probe_face")
        {
            return false;
        }
        face = "probe_face";
        metrics.lineHeight = kLineHeight;
        metrics.ascender = kAscender;
        return true;
    };
    source.glyph = [](std::string_view face, char32_t codepoint)
        -> const gui::GuiGlyphBox*
    {
        if (face != "probe_face")
        {
            return nullptr;
        }
        const auto found = Face().find(codepoint);
        return found == Face().end() ? nullptr : &found->second;
    };

    Check(gui::MeasureGuiText("AB", "probe_face", source) == 2 * kAdvance,
        "measuring is not the sum of advances");
    Check(gui::MeasureGuiText("AC", "probe_face", source) == kAdvance,
        "a codepoint the face does not bake was given a width");

    const std::vector<gui::GuiTextCommand> commands =
        interpreter.BuildTextCommands("text_window", {});
    Check(!commands.empty(), "the window produced no text commands");

    gui::GuiTextLayoutReport report;
    const std::vector<gui::GuiDrawQuad> quads =
        gui::BuildGuiTextQuads(commands, interpreter, source, report);
    Check(!quads.empty(), "no text quads were produced");

    // Quads for one command, found by the pen row they sit on. The fixture
    // gives every string its own y.
    const auto rowAt = [&](int rectY)
    {
        // Baseline: the line box is centred in the 20-tall rect, so it starts
        // at rectY + (20 - 16) / 2 = rectY + 2, and the baseline is the
        // ascender below that. A glyph's top is baseline - bearingY.
        const int top = rectY + (20 - kLineHeight) / 2 + kAscender - kBearingY;
        std::vector<const gui::GuiDrawQuad*> found;
        for (const gui::GuiDrawQuad& quad : quads)
        {
            if (quad.destination.y == top)
            {
                found.push_back(&quad);
            }
        }
        return found;
    };

    {
        const auto left = rowAt(10);
        Check(left.size() == 2u,
            "the left-aligned string produced " + std::to_string(left.size())
                + " quads, expected 2");
        if (left.size() == 2u)
        {
            Check(left[0]->destination.x == 20 + kBearingX,
                "the first glyph is at x=" + std::to_string(
                    left[0]->destination.x)
                    + ", expected the rect's left edge plus the bearing");
            Check(left[1]->destination.x == 20 + kAdvance + kBearingX,
                "the second glyph did not advance by the first's advance");
            Check(left[0]->destination.width == kGlyphWidth
                    && left[0]->destination.height == kGlyphHeight,
                "a glyph quad is " + Show(left[0]->destination)
                    + ", expected the glyph's own box");
            // Source is the page rect, and the texture is the FACE -- so two
            // styles sharing a face share a batch.
            Check(left[0]->source.y == 32 && left[0]->texture == "probe_face",
                "a glyph quad does not sample the face's page");
        }
    }
    {
        // Centred: 200 wide rect, 20 wide string -> pen starts 90 in.
        const auto centred = rowAt(40);
        Check(centred.size() == 2u, "the centred string lost glyphs");
        if (centred.size() == 2u)
        {
            Check(centred[0]->destination.x
                    == 20 + (200 - 2 * kAdvance) / 2 + kBearingX,
                "the centred string starts at x="
                    + std::to_string(centred[0]->destination.x)
                    + ", expected 110 -- the measured width is not deciding "
                      "the pen");
        }
    }
    {
        const auto right = rowAt(70);
        Check(right.size() == 2u, "the right-aligned string lost glyphs");
        if (right.size() == 2u)
        {
            Check(right[0]->destination.x
                    == 20 + 200 - 2 * kAdvance + kBearingX,
                "the right-aligned string starts at x="
                    + std::to_string(right[0]->destination.x)
                    + ", expected 201");
        }
    }
    {
        // The styled string: its colour comes from the TABLE, not from the
        // widget, and nothing in the .gui mentions it.
        const auto styled = rowAt(100);
        Check(styled.size() == 1u, "the styled string produced no quad");
        if (styled.size() == 1u)
        {
            // 0xAABBGGRR from 0xff204060 (AARRGGBB) -> r=0x20, g=0x40, b=0x60.
            Check((styled[0]->colour & 0xFFu) == 0x20u
                    && ((styled[0]->colour >> 8) & 0xFFu) == 0x40u
                    && ((styled[0]->colour >> 16) & 0xFFu) == 0x60u,
                "the styled glyph is not the table's colour");
            Check(styled[0]->texture == "probe_face",
                "the style did not resolve to its face");
        }
    }
    {
        // Baselines agree across rows: every row's glyph top is the same
        // distance below its rect. That is the property a baseline computed
        // from the string rather than the face would break.
        const auto first = rowAt(10);
        const auto second = rowAt(40);
        Check(!first.empty() && !second.empty()
                && second[0]->destination.y - first[0]->destination.y == 30,
            "two rows 30 apart do not place their glyphs 30 apart");
    }

    // --- what is skipped, and counted --------------------------------------
    Check(report.unresolvedFont == 1u,
        "the report counted " + std::to_string(report.unresolvedFont)
            + " unresolvable fonts, expected 1");
    Check(rowAt(130).empty(),
        "a string whose font could not be resolved was drawn anyway");
    Check(report.wrapped == 1u,
        "the report counted " + std::to_string(report.wrapped)
            + " wrapping commands, expected 1");
    Check(report.quads == quads.size(),
        "the report's quad count disagrees with the list");

    // With no source at all, nothing is placed and every command is counted.
    {
        gui::GuiTextLayoutReport empty;
        const std::vector<gui::GuiDrawQuad> none =
            gui::BuildGuiTextQuads(commands, interpreter, {}, empty);
        Check(none.empty() && empty.unresolvedFont == commands.size(),
            "a layout with no font source placed something");
    }

    // --- borderSize insets the text ----------------------------------------
    //
    // The box is at (20,190) 200x20 with a border of (12,4). The text area is
    // therefore (32,194) 176x12, and with a 16-tall line box that does not fit
    // the line centres at 194 + (12-16)/2 = 192, putting the glyph top two
    // above the box's own inset -- which is what "the border shrinks the area
    // the line is centred in" means, and why the y is checked rather than
    // only the x.
    {
        const int borderedTop = 190 + 4 + (12 - kLineHeight) / 2
            + kAscender - kBearingY;
        std::vector<const gui::GuiDrawQuad*> bordered;
        for (const gui::GuiDrawQuad& quad : quads)
        {
            if (quad.destination.y == borderedTop)
            {
                bordered.push_back(&quad);
            }
        }
        Check(bordered.size() == 2u,
            "the bordered string produced " + std::to_string(bordered.size())
                + " quads at the inset baseline, expected 2 -- borderSize is "
                  "not moving the text");
        if (bordered.size() == 2u)
        {
            Check(bordered[0]->destination.x == 20 + 12 + kBearingX,
                "the bordered string starts at x="
                    + std::to_string(bordered[0]->destination.x)
                    + ", expected 33 -- the horizontal inset is not applied");
        }
    }

    // --- the real corpus's own table ---------------------------------------
    //
    // The fixture above is mine, so it proves the code agrees with itself.
    // This proves it agrees with the file the game shipped -- which is what
    // found the lexer gap in the first place: `color = 0xff204060` was being
    // read as the number 0 followed by an identifier `xff204060`, and the
    // parse error landed on a closing brace two lines later. Nothing noticed
    // because nothing had ever consumed this table.
    {
        const fs::path corpus =
            fs::path("Dillen-Game") / "presentation" / "interface"
                / "core.gfx";
        if (!fs::is_regular_file(corpus))
        {
            Check(false, "the corpus interface file is missing at "
                + corpus.string());
        }
        else
        {
            gui::GuiInterpreter real;
            std::string realError;
            if (!real.LoadFile(corpus, realError))
            {
                Check(false, "the corpus core.gfx was refused: " + realError);
            }
            else
            {
                Check(real.BitmapFonts().size() == 13u,
                    "core.gfx declares 13 bitmapfonts, the interpreter found "
                        + std::to_string(real.BitmapFonts().size()));
                // The mapping that made this table worth parsing: a widget
                // writes Arial12_black, and the face that is actually baked
                // is Arial14chi. No amount of looking at the .gui says that.
                const gui::BitmapFontResource* black =
                    real.FindBitmapFont("Arial12_black");
                Check(black != nullptr,
                    "core.gfx's Arial12_black style was not parsed");
                if (black != nullptr)
                {
                    Check(black->fontName == "Arial14chi",
                        "Arial12_black resolves to '" + black->fontName
                            + "', expected Arial14chi");
                    // 0xff000000: opaque black.
                    Check(black->color.a > 0.99f
                            && black->color.r < 0.01f
                            && black->color.g < 0.01f
                            && black->color.b < 0.01f,
                        "Arial12_black is not opaque black");
                    Check(black->colorOverrides.size() == 8u,
                        "Arial12_black declares 8 colour overrides, parsed "
                            + std::to_string(black->colorOverrides.size()));
                }
                // The OTHER table. A widget's font name may be in either, and
                // reading only one leaves the second most used style in the
                // corpus -- Arial12_headline, 110 uses -- unresolvable.
                Check(real.OutlineFonts().size() == 54u,
                    "core.gfx declares 54 outline fonts, the interpreter "
                    "found " + std::to_string(real.OutlineFonts().size()));
                const gui::OutlineFontResource* headline =
                    real.FindOutlineFont("Arial12_headline");
                Check(headline != nullptr,
                    "Arial12_headline is not in the outline table");
                if (headline != nullptr)
                {
                    Check(!headline->fontName.empty() && headline->height > 0,
                        "the outline font carries no family or height");
                }
                // The two tables are DISJOINT in this corpus: 13 bitmap
                // styles, 54 outline, no name in both. So the layout's
                // precedence -- bitmap first -- is a decision made in advance
                // for a case the corpus does not currently present, not a
                // rule arbitrating a real conflict. Asserted as disjoint
                // because that is the fact, and because a future overlap is
                // exactly when somebody should come back and check that
                // preferring the baked face is still right.
                //
                // Worth recording: the first version of this assertion
                // claimed `impact` was in both, read off a grep whose output
                // interleaved `name` and `fontname` values. It is a fontname
                // in the bitmap table, not a style. The probe caught it.
                for (const auto& entry : real.BitmapFonts())
                {
                    Check(real.FindOutlineFont(entry.first) == nullptr,
                        "the style '" + entry.first + "' is now in both font "
                        "tables -- the layout prefers the bitmap one, and "
                        "somebody should confirm that is still right");
                }
            }
        }
    }

    {
        auto command = commands.front();
        command.rect = {10, 20, 30, 80};
        command.wrap = true;
        command.lineSpacing = 3;
        command.text = "AB B";
        auto wrappingSource = source;
        const gui::GuiGlyphBox space{0, 0, 0, 0, 0, 0, kAdvance};
        wrappingSource.glyph = [&](std::string_view face, char32_t codepoint) {
            return codepoint == U' ' ? &space : source.glyph(face, codepoint);
        };
        gui::GuiTextLayoutReport wrappingReport;
        auto placed = gui::BuildGuiTextQuads({command}, interpreter, wrappingSource, wrappingReport);
        Check(placed.size() == 3 && placed[0].destination.y == 20 + kAscender - kBearingY
            && placed[2].destination.y - placed[0].destination.y == kLineHeight + 3
            && placed[2].destination.x == 10 + kBearingX && placed[2].hasClip,
            "word wrapping did not preserve whole words, spacing or the text-box clip");
        command.text = "ABABA";
        command.rect.width = 20;
        placed = gui::BuildGuiTextQuads({command}, interpreter, wrappingSource, wrappingReport);
        Check(placed.size() == 5 && placed[2].destination.y > placed[1].destination.y
            && placed[4].destination.y > placed[3].destination.y,
            "a word wider than the box did not split at glyph boundaries");
        command.text = "\xE5\x9B\xBD\xE5\x9B\xBD\xE5\x9B\xBD";
        placed = gui::BuildGuiTextQuads({command}, interpreter, wrappingSource, wrappingReport);
        Check(placed.size() == 3 && placed[2].destination.y > placed[1].destination.y,
            "UTF-8 wrapping split bytes instead of glyphs");
        command.wrap = false;
        command.lineSpacing = 0;
        command.text = "A\r\n\r\nB\n";
        placed = gui::BuildGuiTextQuads({command}, interpreter, wrappingSource, wrappingReport);
        Check(placed.size() == 2 && placed[1].destination.y - placed[0].destination.y == 2 * kLineHeight
            && wrappingReport.missingGlyphs == 0, "CRLF and blank lines did not preserve baselines");
        command.text = "A\tB";
        command.rect.width = 100;
        placed = gui::BuildGuiTextQuads({command}, interpreter, wrappingSource, wrappingReport);
        Check(placed.size() == 2 && placed[1].destination.x - placed[0].destination.x == 5 * kAdvance,
            "tab spacing did not use four space advances");
        command.text = "AB\nAB";
        command.wrap = true;
        command.clipRect = {15, 25, 10, 5};
        command.hasClipRect = true;
        placed = gui::BuildGuiTextQuads({command}, interpreter, wrappingSource, wrappingReport);
        Check(!placed.empty() && placed.front().hasClip && placed.front().clip.x == 15
            && placed.front().clip.y == 25 && placed.front().clip.width == 10 && placed.front().clip.height == 5,
            "multiline text lost the intersection with its ancestor clip");
        command.rect.height = 0;
        placed = gui::BuildGuiTextQuads({command}, interpreter, wrappingSource, wrappingReport);
        Check(placed.empty(), "a zero-height wrapped text box still emitted glyphs");
        auto verticalDefinition = *command.definition;
        verticalDefinition.writingMode = "vertical_rl";
        command.definition = &verticalDefinition;
        command.text = "AB国AB";
        command.rect = {10, 20, 64, 32};
        command.hasClipRect = false;
        command.alignment = gui::GuiTextAlignment::Right;
        placed = gui::BuildGuiTextQuads({command}, interpreter, wrappingSource, wrappingReport);
        Check(placed.size() == 5 && placed[0].destination.x == 62 && placed[0].destination.y == 25
            && placed[1].destination.x == 62 && placed[1].destination.y == 41
            && placed[2].destination.x == 46 && placed[2].destination.y == 25
            && placed[4].destination.x == 30 && placed[4].hasClip,
            "vertical text did not keep upright glyphs and wrap top-to-bottom, right-to-left");
        command.text = "A\r\n\r\nB";
        placed = gui::BuildGuiTextQuads({command}, interpreter, wrappingSource, wrappingReport);
        Check(placed.size() == 2 && placed[0].destination.x - placed[1].destination.x == 32,
            "vertical explicit newlines did not preserve blank columns");
        command.rect.height = 0;
        placed = gui::BuildGuiTextQuads({command}, interpreter, wrappingSource, wrappingReport);
        Check(placed.empty(), "zero-height vertical text emitted glyphs");
    }

    if (failures != 0)
    {
        std::cerr << "gui text layout: " << failures << " failure(s)\n";
        return 3;
    }
    std::cout << "gui text layout: passed (style table, pen advance, three "
              << "alignments and a shared baseline, " << quads.size()
              << " glyph quads)\n";
    return 0;
}

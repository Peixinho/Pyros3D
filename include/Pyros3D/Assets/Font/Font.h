//============================================================================
// Name        : Font.h
// Author      : Duarte Peixinho
// Version     :
// Copyright   : ;)
// Description : Font
//============================================================================

#ifndef FONT_H
#define FONT_H

#include <Pyros3D/Assets/Texture/Texture.h>
#include <Pyros3D/Core/Logs/Log.h>
#include <Pyros3D/Other/Export.h>
#include <memory>
#define generic GenericFromFreeTypeLibrary
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_GLYPH_H
// FT_Property_Set, for the sdf module's spread - see Font's constructor.
#include FT_MODULE_H
#undef generic

#define MAP_SIZE 1024

namespace p3d {

	struct glyph_properties
	{
		glyph_properties() : advance(0.f) {}

		// offset.x is the glyph's LEFT SIDE BEARING and offset.y how far
		// its ink drops below the baseline - both in pixels, both from
		// FreeType's control box.
		Vec2 offset;
		Vec2 size;
		Vec2 startingPoint;
		// The font's own designed advance for this glyph: how far the pen
		// moves to the next character, which is not the same as the ink
		// width plus a bearing. Text used to step by (width + bearing),
		// which is why text set with this renderer looked evenly but
		// wrongly spaced - the left bearing ended up as a gap AFTER each
		// glyph instead of before it.
		f32 advance;
	};

	class PYROS3D_API Font {

	private:

		// Font Path
		std::string font;

		f32 fontSize;

		// Font Map
		std::shared_ptr<Texture> glyphMap;

		// Glyph Map Data (MAP_SIZE x MAP_SIZE; empty when headless - see SetHeadless)
		std::vector<uchar> glyphMapData;

		// Font Glyphs Properties
		std::map<char, glyph_properties> glyphs;

		// Last Glyph Pixel Position
		uint32 lastGlyphWidth, lastGlyphRow;
		// The tallest glyph in the atlas row being filled: the next row starts under it.
		uint32 rowHeight = 0;

		// Free Type Specifics
		FT_Library ft;
		FT_Face face;

		// The font file, shared by every Font made from the same one (FreeType reads it for as long as the face lives)
		std::shared_ptr<const std::vector<uchar> > memory;

		// See GetSpaceAdvance()/GetLineHeight()/GetAscender().
		bool isSDF;
		// The distance field is made from the glyph drawn as a picture, not
		// from its outline (see the constructor).
		bool sdfFromBitmap = false;
		bool commonBaked = false;          // (see CreateText)
		uint32 sdfSpread;
		f32 spaceAdvance;
		f32 lineHeight;
		f32 ascender, descender;

	public:

		// sdf bakes a signed distance field instead of a coverage bitmap.
		// The atlas is then resolution independent: one bake looks sharp at
		// any size, where a coverage atlas is only crisp at the size it was
		// baked and softens either side of it. Costs a wider cell per glyph
		// (the field needs room to spread past the ink) and a shader that
		// knows to threshold it - see ShaderUsage::TextSDF.
		Font(const std::string &font, const f32 size, bool sdf = false);
		// The path that names the engine's built-in font (Barlow SemiBold, embedded): a UIText or
		// a Font given it needs no font file - the default loading screen's text is set in it.
		static const char* BuiltinDefault() { return "builtin:default"; }
		// A process that draws nothing (a dedicated server): fonts still measure text - every glyph's
		// size and advance - but bake no glyph atlas and make no texture for one. A game's UI loaded
		// on a server held a megabyte of atlas and another of texture for every font and size.
		static void SetHeadless(const bool on);
		static bool IsHeadless();
		bool IsSDF() const { return isSDF; }
		// Pixels the field extends beyond the glyph's ink on every side.
		f32 GetSDFSpread() const { return (f32)sdfSpread; }

		// Create Text
		// It adds each char to the texture
		void CreateText(const std::string &text);

		virtual ~Font();

		// Observing raw for draw paths; Font keeps the owning shared_ptr.
		Texture* GetTexture() { return glyphMap.get(); }
		const std::shared_ptr<Texture> &GetTextureShared() const { return glyphMap; }

		// Not exposed before this - the constructor's path was stored in
		// the private `font` member (used later by CreateText()) but
		// never readable back, same as Model/Texture were before Phase 1
		// of scene serialization added their path getters.
		const std::string &GetPath() const { return font; }

		f32 GetFontSize();

		// The font's own metrics, so callers do not have to invent them.
		// A space has no bitmap, so it never reaches the glyph map at all
		// and its advance has to be carried separately; line height is the
		// designed leading, not a multiple of whatever the tallest glyph
		// seen so far happened to be.
		f32 GetSpaceAdvance() const { return spaceAdvance; }
		f32 GetLineHeight() const { return lineHeight; }
		// Above and below the baseline, in pixels. Descender is negative.
		// These describe the box the font was DESIGNED to occupy, which is
		// what text should be aligned by - aligning by the ink instead
		// makes "PYROS3D" and "Play" sit at different heights in the same
		// row, because one has no descenders and the other does.
		f32 GetAscender() const { return ascender; }
		f32 GetDescender() const { return descender; }

		const std::map<char, glyph_properties> &GetGlyphs() const { return glyphs; }     // (as they are: a text asked for a copy of them all for each letter it laid)
		// Text arrives as UTF-8 and a glyph here is one byte: this is the
		// string with every character from U+0080 to U+00FF as its one
		// Latin-1 byte (the accented letters of Portuguese, Spanish, French,
		// German...) and anything beyond as '?'. Bytes that are not UTF-8
		// are taken to be Latin-1 already and left alone.
		static std::string ToLatin1(const std::string &utf8);

		// How wide `text` is, at the size it was baked at - multiply by
		// (drawn size / GetFontSize()) for anything else. Uses the same
		// advances Text steps the pen by, including the space's, so a caret
		// placed with this lands exactly between the glyphs rather than
		// approximately: measuring and laying out have to agree or the
		// caret drifts a pixel per character.
		f32 MeasureAdvance(const std::string &text) const;
	};

};

#endif /* FONT_H */
//============================================================================
// Name        : UIImage
// Author      : Duarte Peixinho
// Version     :
// Copyright   : ;)
// Description : Textured, tinted, optionally 9-sliced quad on a canvas
//============================================================================

#ifndef UIIMAGE_H
#define	UIIMAGE_H

#include <Pyros3D/Rendering/Components/Rendering/RenderingComponent.h>
#include <Pyros3D/Rendering/Components/UI/UIRect.h>
#include <Pyros3D/Assets/Renderable/Primitives/Primitive.h>
#include <Pyros3D/Other/Export.h>
#include <memory>

namespace p3d {

	// The quad itself. Regenerated whenever the solved rect changes size,
	// rather than drawn as a unit quad scaled by the owner's transform,
	// because 9-slicing is incompatible with scaling by definition: the
	// whole point of a border is that it does NOT stretch. Keeping one code
	// path for both cases means a sliced and an unsliced image behave
	// identically everywhere else.
	class PYROS3D_API UIQuad : public Primitive {

	public:

		UIQuad();

		// width/height in canvas units; pivot decides where the local
		// origin sits (matching UIRect's pivot, so the mesh lines up with
		// the position UIRect wrote). border is (left, top, right, bottom)
		// in canvas units - all zero builds a plain 2-triangle quad.
		// textureSize is what the border is measured against in UV space.
		// flipV: the picture's rows run bottom to top (a render target on
		// OpenGL) - v is turned over so it still shows the right way up.
		void Rebuild(const f32 width, const f32 height, const Vec2 &pivot,
			const Vec4 &border, const Vec2 &textureSize, const bool flipV = false, const bool cover = false);

		// Only `amount` (0..1) of a sweep round the rect's centre: a fan from the centre to the rect's edge, from
		// `originDeg` (0 to the right, 90 up), `sweepDeg` long, clockwise or not - the picture under it cut exactly
		// there (its corners kept). A dial's arc, a countdown's pie.
		void RebuildRadial(const f32 width, const f32 height, const Vec2 &pivot,
			const f32 amount, const f32 originDeg, const f32 sweepDeg, const bool clockwise);
	};

	class PYROS3D_API UIImage : public RenderingComponent {

	public:

		UIImage(const Vec4 &tint = Vec4(1.f, 1.f, 1.f, 1.f));
		virtual ~UIImage();

		virtual uint32 GetComponentType() const { return ComponentType::UIImage; }

		// Tint multiplies the texture. With no texture set the image is a
		// solid rectangle of this colour, which is what makes panels and
		// bars work without any art at all.
		void SetTint(const Vec4 &tint);
		// The AUTHORED tint - what serialization, the inspector and style
		// extraction all read. Deliberately not what is on screen: a
		// UIButton drives its states through SetDisplayTint below, and if
		// that wrote here then saving a scene would capture whatever frame
		// of a hover fade the button happened to be in, and "extract a style
		// from this element" would promote it.
		const Vec4 &GetTint() const { return tint; }

		// Transient, never serialized. Same split as UIRect::SetStateOffset,
		// and for the same reason.
		void SetDisplayTint(const Vec4 &tint);
		const Vec4 &GetDisplayTint() const { return displayTint; }

		// NULL clears back to the shared 1x1 white texture, so the material
		// keeps a single shader variant either way - swapping between
		// "textured" and "untextured" variants at runtime would recompile a
		// shader in the middle of a frame.
		void SetTexture(const std::shared_ptr<Texture> &texture);
		const std::shared_ptr<Texture> &GetTexture() const { return texture; }

		// 9-slice borders in canvas units: (left, top, right, bottom). All
		// zero (the default) means a plain stretched quad.
		void SetBorder(const Vec4 &border);
		const Vec4 &GetBorder() const { return border; }

		// Cover: the picture keeps its own shape and fills the rect - what does not fit is cut off, evenly at both ends -
		// where it is otherwise stretched to the rect. For a full-screen picture on a screen of any shape. Off by
		// default; a border (9-slice) or a radial fill goes before it.
		void SetCover(const bool on) { if (on != cover) { cover = on; built = false; } }
		bool GetCover() const { return cover; }

		// Called by UICanvas once its layout pass has solved this element's
		// rect. Rebuilds the mesh only when the size actually changed.
		// Radial fill: the image shown over `amount` (0..1) of a sweep round its centre - from `originDeg` (0 to the
		// right, 90 up), `sweepDeg` long, clockwise or not (a gauge's arc: 225, 270, clockwise). Off by default; the
		// whole image then.
		void SetRadialFill(const f32 amount, const f32 originDeg = 90.f, const f32 sweepDeg = 360.f, const bool clockwise = true);
		void SetFillAmount(const f32 amount);
		void ClearFill();
		bool HasRadialFill() const { return radial; }
		f32 GetFillAmount() const { return fillAmount; }
		f32 GetFillOrigin() const { return fillOrigin; }
		f32 GetFillSweep() const { return fillSweep; }
		bool GetFillClockwise() const { return fillClockwise; }

		void OnRectSolved(const UIRectValue &rect, const Vec2 &pivot);

		// One 1x1 opaque white texture shared by every untextured image.
		static const std::shared_ptr<Texture> &WhiteTexture();

	private:

		std::shared_ptr<Texture> texture;
		Vec4 tint;
		Vec4 displayTint;
		Vec4 border;

		// What the mesh currently reflects, so a canvas solving every frame
		// doesn't rebuild vertex buffers every frame.
		bool cover;
		bool radial;
		f32 fillAmount, fillOrigin, fillSweep;
		bool fillClockwise;
		f32 builtFill;

		f32 builtWidth, builtHeight;
		Vec2 builtPivot;
		Vec4 builtBorder;
		bool built;
	};

};

#endif	/* UIIMAGE_H */

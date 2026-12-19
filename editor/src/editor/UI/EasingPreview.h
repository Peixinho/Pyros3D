#pragma once
//============================================================================
// Name        : EasingPreview.h
// Description : Read-only thumbnail of an easing curve, plus the combo that
//               picks one. Both the animation key popup and the particle
//               inspector draw these, and both evaluate p3d::Ease() to do it -
//               so the picture cannot drift away from what actually plays.
//               That is the whole reason this is shared rather than two
//               local helpers: a preview redrawn from a second copy of the
//               formulas is worse than no preview at all.
//============================================================================

#include <Pyros3D/Core/Math/Easing.h>
#include <Pyros3D/Utils/Tween/Tweens.h>
#include <imgui.h>
#include <functional>
#include <string>

namespace EasingUI {

	// Curve thumbnail. x is the normalised span parameter, y the value it
	// maps to - so the straight diagonal IS linear, and any bow away from it
	// is the easing. The faint diagonal stays drawn underneath as the
	// reference to read that bow against.
	// Any curve t -> v, drawn the same way: what Curve() below and the
	// tween pickers share.
	inline void CurveOf(const std::function<float(float)> &f, const ImVec2 &size = ImVec2(120.f, 52.f),
		const bool step = false)
	{
		ImDrawList* dl = ImGui::GetWindowDrawList();
		const ImVec2 p0 = ImGui::GetCursorScreenPos();
		const ImVec2 p1(p0.x + size.x, p0.y + size.y);

		dl->AddRectFilled(p0, p1, IM_COL32(22, 24, 30, 255), 3.f);
		dl->AddRect(p0, p1, IM_COL32(70, 75, 90, 255), 3.f);

		const float pad = 6.f;
		const float w = size.x - pad * 2.f, h = size.y - pad * 2.f;
		const ImVec2 a(p0.x + pad, p1.y - pad);          // (t=0, v=0)
		const ImVec2 b(p1.x - pad, p0.y + pad);          // (t=1, v=1)
		dl->AddLine(a, b, IM_COL32(70, 75, 90, 160), 1.f);

		// Sampled rather than drawn analytically: Ease() is the authority,
		// and sampling it is what makes that true of the picture too.
		const int kSamples = 48;
		ImVec2 prev(a.x, a.y);
		for (int i = 1; i <= kSamples; i++)
		{
			const float t = (float)i / (float)kSamples;
			float v = f(t);
			// Bezier tangents (and back / elastic tweens) push the curve
			// outside [0,1]; clamp only
			// the DRAWING so an overshoot stays inside the box instead of
			// scribbling over the panel.
			if (v < -0.25f) v = -0.25f;
			if (v > 1.25f) v = 1.25f;
			const ImVec2 cur(p0.x + pad + t * w, p1.y - pad - v * h);
			dl->AddLine(prev, cur, IM_COL32(120, 200, 255, 255), 1.8f);
			prev = cur;
		}

		// Step holds at zero and then jumps, which as a flat line alone is
		// indistinguishable from a bug - the riser says "this is deliberate".
		if (step)
			dl->AddLine(ImVec2(b.x, a.y), b, IM_COL32(120, 200, 255, 120), 1.5f);

		ImGui::Dummy(size);
	}

	inline void Curve(const unsigned char mode, const float outTangent = 1.f,
		const float inTangent = 1.f, const ImVec2 &size = ImVec2(120.f, 52.f))
	{
		CurveOf([mode, outTangent, inTangent](float t) { return p3d::Ease(t, mode, outTangent, inTangent); },
			size, mode == p3d::INTERP_STEP);
	}

	// A tween's easing (Tweens::EaseByName - what plays, not a copy of it).
	inline void TweenCurve(const std::string &ease, const ImVec2 &size = ImVec2(120.f, 52.f))
	{
		const ptween::Ease f = p3d::Tweens::EaseByName(ease);
		CurveOf([&f](float t) { return f(t); }, size);
	}

	// The tween easings, by name: each shows its curve while hovered.
	// Returns true on the frame the choice changes.
	inline bool TweenPicker(const char* label, std::string &ease)
	{
		bool changed = false;
		ImGui::SetNextItemWidth(140.f);
		if (ImGui::BeginCombo(label, ease.c_str()))
		{
			const std::vector<std::string> &names = p3d::Tweens::EaseNames();
			for (size_t i = 0; i < names.size(); i++)
			{
				const bool sel = (ease == names[i]);
				if (ImGui::Selectable(names[i].c_str(), sel)) { ease = names[i]; changed = true; }
				if (ImGui::IsItemHovered())
				{
					ImGui::BeginTooltip();
					TweenCurve(names[i]);
					ImGui::EndTooltip();
				}
				if (sel) ImGui::SetItemDefaultFocus();
			}
			ImGui::EndCombo();
		}
		return changed;
	}

	// The modes as menu items: the original six, then one submenu per tween
	// family (Quad, Cubic, ... Bounce: in, out, in/out), each item showing
	// its curve while hovered. `pick` is called with the mode chosen.
	inline void ModeMenuItems(const int current, const std::function<void(unsigned char)> &pick,
		const bool allowBezier = true)
	{
		for (unsigned m = 0; m < p3d::kInterpolationFirstTweenMode; m++)
		{
			if (m == p3d::INTERP_BEZIER && !allowBezier) continue;
			if (ImGui::MenuItem(p3d::InterpolationModeName((unsigned char)m), NULL, current == (int)m)) pick((unsigned char)m);
		}
		ImGui::Separator();
		for (unsigned f = p3d::kInterpolationFirstTweenMode; f < p3d::kInterpolationModeCount; f += 3)
		{
			std::string family = p3d::InterpolationModeName((unsigned char)f);
			family = family.substr(0, family.find(' '));
			const bool inside = current >= (int)f && current < (int)f + 3;
			if (!ImGui::BeginMenu((family + (inside ? " *" : "")).c_str())) continue;
			for (unsigned m = f; m < f + 3; m++)
			{
				if (ImGui::MenuItem(p3d::InterpolationModeName((unsigned char)m), NULL, current == (int)m)) pick((unsigned char)m);
				if (ImGui::IsItemHovered())
				{
					ImGui::BeginTooltip();
					Curve((unsigned char)m);
					ImGui::EndTooltip();
				}
			}
			ImGui::EndMenu();
		}
	}

	// Mode combo + thumbnail. Returns true on the frame the mode changes;
	// `outMode` is updated in place. `allowBezier` is false for ramps with
	// only two ends (particles), where there is no next key to take an
	// incoming tangent from.
	inline bool Picker(const char* label, unsigned char &outMode, const bool allowBezier = true)
	{
		bool changed = false;
		ImGui::SetNextItemWidth(140.f);
		if (ImGui::BeginCombo(label, p3d::InterpolationModeName(outMode), ImGuiComboFlags_HeightLarge))
		{
			for (unsigned m = 0; m < p3d::kInterpolationModeCount; m++)
			{
				if (m == p3d::INTERP_BEZIER && !allowBezier) continue;
				if (m == p3d::kInterpolationFirstTweenMode) ImGui::Separator();
				const bool sel = (outMode == (unsigned char)m);
				if (ImGui::Selectable(p3d::InterpolationModeName((unsigned char)m), sel))
				{
					outMode = (unsigned char)m;
					changed = true;
				}
				if (ImGui::IsItemHovered())
				{
					ImGui::BeginTooltip();
					Curve((unsigned char)m);
					ImGui::EndTooltip();
				}
				if (sel) ImGui::SetItemDefaultFocus();
			}
			ImGui::EndCombo();
		}
		return changed;
	}

}

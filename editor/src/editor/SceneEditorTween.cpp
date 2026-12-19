#include "SceneEditor.h"
#include <Pyros3D/Utils/Tween/TweenComponent.h>
#include "UI/EasingPreview.h"
#include "imgui.h"
#include <cstring>

// Tween components in the editor: one property of an object eased to a value
// when the game starts. Socket commands get_tweens / add_tween / set_tween /
// remove_tween / play_tween; the inspector's Tween sections go through them
// too, so every edit is one undo step.

namespace {

	// The object's Tween components, in the order they were added (which is
	// the order of "index" in the commands, and of the scene file).
	std::vector<TweenComponent*> TweensOf(GameObject* go)
	{
		std::vector<TweenComponent*> out;
		if (!go) return out;
		const std::vector<std::shared_ptr<IComponent> > &comps = go->GetComponents();
		for (size_t i = 0; i < comps.size(); i++)
			if (comps[i] && comps[i]->GetComponentType() == ComponentType::Tween) out.push_back(static_cast<TweenComponent*>(comps[i].get()));
		return out;
	}

	const char* kTweenKeys[] = { "property", "to", "relative", "duration", "delay", "ease", "repeat", "yoyo", "playOnStart", "realTime" };

	json Describe(const TweenComponent* tw)
	{
		json j;
		j["property"] = TweenComponent::PropertyName(tw->GetProperty());
		const Vec4 &to = tw->GetTo();
		const f32 all[4] = { to.x, to.y, to.z, to.w };
		json tj = json::array();
		for (uint32 i = 0; i < TweenComponent::PropertyComponents(tw->GetProperty()); i++) tj.push_back(all[i]);
		j["to"] = tj;
		j["relative"] = tw->GetRelative();
		j["duration"] = tw->GetDuration();
		j["delay"] = tw->GetDelay();
		j["ease"] = tw->GetEase();
		j["repeat"] = tw->GetRepeat();
		j["yoyo"] = tw->GetYoyo();
		j["playOnStart"] = tw->GetPlayOnStart();
		j["realTime"] = tw->GetRealTime();
		j["playing"] = tw->IsPlaying();
		return j;
	}

	// What a command may set, checked before anything is changed.
	bool Validate(const json &settings, std::string &err)
	{
		if (settings.contains("property")) {
			const std::string p = settings["property"].is_string() ? settings["property"].get<std::string>() : std::string();
			bool known = false;
			for (uint32 i = 0; i < TweenComponent::PropertyCount; i++) if (p == TweenComponent::PropertyName(i)) known = true;
			if (!known) { err = "unknown property '" + p + "' (position, rotation, scale, uiOffset, uiSize, uiTint, textColor)"; return false; }
		}
		if (settings.contains("ease")) {
			bool found = false;
			if (settings["ease"].is_string()) Tweens::EaseByName(settings["ease"].get<std::string>(), &found);
			if (!found) { err = "unknown ease (get_tweens lists them as \"eases\")"; return false; }
		}
		if (settings.contains("to") && (!settings["to"].is_array() || settings["to"].empty() || settings["to"].size() > 4)) {
			err = "to: an array of 2 to 4 numbers";
			return false;
		}
		return true;
	}
}

// get_tweens {name|id}; add_tween {name|id, property, to, ...}; set_tween {name|id, index, ...};
// remove_tween {name|id, index}; play_tween {name|id, index} in Play. Settings: property
// (position, rotation, scale, uiOffset, uiSize, uiTint, textColor), to ([x, y, z] / [x, y] /
// [r, g, b, a]; rotation in radians), relative, duration, delay, ease (a pTween name), repeat
// (-1 forever), yoyo, playOnStart, realTime.
bool SceneEditor::AgentTween(const std::string& command, const json& a, json& out, std::string& errOut)
{
	const json args = a.is_object() ? a : json::object();
	SceneObject* target = NULL;
	if (args.contains("id")) target = sceneObjects->GetSceneObject(args.value("id", 0u));
	else if (args.contains("name"))
	{
		const std::string name = args.value("name", std::string());
		for (std::map<uint32, SceneObject*>::const_iterator i = sceneObjects->GetList().begin(); i != sceneObjects->GetList().end() && !target; ++i)
			if (i->second && i->second->GetType() == SceneObjectTypes::GAMEOBJECT && i->second->GetName() == name) target = i->second;
	}
	else target = SelectedSceneObject;
	if (!target || target->GetType() != SceneObjectTypes::GAMEOBJECT) { errOut = "object not found (name, id, or a selection)"; return false; }
	GameObject* go = (GameObject*)target->GetPTR();
	const uint32 id = target->GetID();
	const std::vector<TweenComponent*> tweens = TweensOf(go);
	const int index = args.value("index", 0);

	if (command == "get_tweens")
	{
		json list = json::array();
		for (size_t i = 0; i < tweens.size(); i++) list.push_back(Describe(tweens[i]));
		out["tweens"] = list;
		out["eases"] = Tweens::EaseNames();
		return true;
	}
	if (command == "play_tween")
	{
		if (!playMode) { errOut = "tweens play in Play"; return false; }
		if (index < 0 || index >= (int)tweens.size()) { errOut = "no Tween at that index"; return false; }
		tweens[index]->Play();
		return AgentTween("get_tweens", json{ { "id", id } }, out, errOut);
	}
	if (playMode) { errOut = "stop play mode first"; return false; }
	json settings = json::object();
	for (const char* k : kTweenKeys) if (args.contains(k)) settings[k] = args[k];
	if (!Validate(settings, errOut)) return false;
	if (command == "add_tween" || command == "set_tween")
	{
		const bool add = command == "add_tween";
		if (!add && (index < 0 || index >= (int)tweens.size())) { errOut = "no Tween at that index (add_tween)"; return false; }
		const bool ok = EditSubtreeJson(id, [settings, add, index](json &tree, std::string &err) {
			json &comps = tree["root"]["components"];
			if (add)
			{
				// (a new one bobs the object: a visible start)
				json c = { { "type", "Tween" }, { "property", "position" }, { "to", { 0.f, 0.5f, 0.f } }, { "relative", true },
					{ "duration", 1.f }, { "ease", "inOutSine" }, { "repeat", -1 }, { "yoyo", true }, { "playOnStart", true } };
				for (json::const_iterator k = settings.begin(); k != settings.end(); ++k) c[k.key()] = k.value();
				if (!comps.is_array()) comps = json::array();
				comps.push_back(c);
				return true;
			}
			int seen = 0;
			for (size_t i = 0; comps.is_array() && i < comps.size(); i++)
			{
				if (comps[i].value("type", std::string()) != "Tween") continue;
				if (seen++ != index) continue;
				for (json::const_iterator k = settings.begin(); k != settings.end(); ++k) comps[i][k.key()] = k.value();
				return true;
			}
			err = "no Tween at that index";
			return false;
		}, add ? "Add Tween" : "Edit Tween", errOut);
		if (!ok) return false;
		if (SceneObject* now = sceneObjects->GetSceneObject(id)) SelectSceneObject(now);
		return AgentTween("get_tweens", json{ { "id", id } }, out, errOut);
	}
	if (command == "remove_tween")
	{
		const bool ok = EditSubtreeJson(id, [index](json &tree, std::string &err) {
			json &comps = tree["root"]["components"];
			int seen = 0;
			for (size_t i = 0; comps.is_array() && i < comps.size(); i++)
			{
				if (comps[i].value("type", std::string()) != "Tween") continue;
				if (seen++ == index) { comps.erase(comps.begin() + i); return true; }
			}
			err = "no Tween at that index";
			return false;
		}, "Remove Tween", errOut);
		if (!ok) return false;
		if (SceneObject* now = sceneObjects->GetSceneObject(id)) SelectSceneObject(now);
		out["ok"] = true;
		return true;
	}
	errOut = "unknown tween command " + command;
	return false;
}

void SceneEditor::DrawTweenProperties(GameObject* go, uint32 goId)
{
	const std::vector<TweenComponent*> tweens = TweensOf(go);
	for (size_t k = 0; k < tweens.size(); k++)
	{
		TweenComponent* tw = tweens[k];
		const std::string header = tweens.size() > 1 ? "Tween " + std::to_string(k + 1) + "##props_tween" + std::to_string(k) : "Tween##props_tween0";
		if (!ImGui::CollapsingHeader(header.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) continue;
		ImGui::PushID((int)k + 7000);
		// In Play an edit changes the live component (and Play/Stop work);
		// out of it, every edit is a set_tween: one undo step, saved.
		auto set = [&](const char* key, const json &v) {
			if (!playMode) pendingFoliageOp = { { "cmd", "set_tween" }, { "id", goId }, { "index", (int)k }, { key, v } };
		};

		if (playMode)
		{
			ImGui::TextDisabled("%s", tw->IsPlaying() ? "playing" : "stopped");
			ImGui::SameLine();
			if (ImGui::SmallButton("Play")) tw->Play();
			ImGui::SameLine();
			if (ImGui::SmallButton("Stop")) tw->Stop();
		}
		else
			ImGui::TextDisabled("Plays in Play%s.", tw->GetPlayOnStart() ? " when the game starts" : " when a script calls play()");

		int prop = (int)tw->GetProperty();
		ImGui::SetNextItemWidth(-1.f);
		const char* labels[TweenComponent::PropertyCount] = { "Position", "Rotation", "Scale", "UI offset", "UI size", "UI tint", "Text colour" };
		if (ImGui::Combo("##property", &prop, labels, TweenComponent::PropertyCount))
		{
			if (playMode) tw->SetProperty((uint32)prop);
			else set("property", TweenComponent::PropertyName((uint32)prop));
		}

		// The value it goes to (or by): rotation shown in degrees, kept in radians.
		const uint32 n = TweenComponent::PropertyComponents(tw->GetProperty());
		Vec4 to = tw->GetTo();
		const bool rotation = tw->GetProperty() == TweenComponent::Rotation;
		const bool colour = n == 4;
		f32 v[4] = { to.x, to.y, to.z, to.w };
		if (rotation) for (int i = 0; i < 3; i++) v[i] = (f32)RADTODEG(v[i]);
		ImGui::SetNextItemWidth(-1.f);
		bool edited = false;
		const char* fmt = rotation ? (tw->GetRelative() ? "by %.1f°" : "to %.1f°") : (tw->GetRelative() ? "by %.3f" : "to %.3f");
		if (colour) edited = ImGui::ColorEdit4("##to", v);
		else if (n == 2) edited = ImGui::DragFloat2("##to", v, 0.5f, 0.f, 0.f, fmt);
		else edited = ImGui::DragFloat3("##to", v, rotation ? 0.5f : 0.01f, 0.f, 0.f, fmt);
		if (rotation) for (int i = 0; i < 3; i++) v[i] = (f32)DEGTORAD(v[i]);
		if (edited && playMode) tw->SetTo(Vec4(v[0], v[1], v[2], v[3]));
		if (!playMode && ImGui::IsItemDeactivatedAfterEdit())
		{
			json tj = json::array();
			for (uint32 i = 0; i < n; i++) tj.push_back(v[i]);
			set("to", tj);
		}

		bool relative = tw->GetRelative();
		if (ImGui::Checkbox("Relative", &relative)) { if (playMode) tw->SetRelative(relative); else set("relative", relative); }
		if (ImGui::IsItemHovered()) ImGui::SetTooltip("On: the value is added to where the property is when it starts.\nOff: it goes to the value.");

		auto seconds = [&](const char* label, const char* key, f32 value, const char* fmt2) {
			ImGui::SetNextItemWidth(-1.f);
			const bool changed = ImGui::DragFloat(label, &value, 0.01f, 0.f, 60.f, fmt2);
			if (changed && playMode) { if (!strcmp(key, "duration")) tw->SetDuration(value); else tw->SetDelay(value); }
			if (!playMode && ImGui::IsItemDeactivatedAfterEdit()) set(key, value);
		};
		seconds("##duration", "duration", tw->GetDuration(), "takes %.2f s");
		seconds("##delay", "delay", tw->GetDelay(), "after %.2f s");

		std::string ease = tw->GetEase();
		if (EasingUI::TweenPicker("Ease", ease)) { if (playMode) tw->SetEase(ease); else set("ease", ease); }
		EasingUI::TweenCurve(tw->GetEase());

		bool forever = tw->GetRepeat() < 0;
		if (ImGui::Checkbox("Loop", &forever)) { if (playMode) tw->SetRepeat(forever ? -1 : 0); else set("repeat", forever ? -1 : 0); }
		if (!forever)
		{
			ImGui::SameLine();
			int times = tw->GetRepeat();
			ImGui::SetNextItemWidth(90.f);
			if (ImGui::InputInt("repeats", &times) && times >= 0) { if (playMode) tw->SetRepeat(times); else set("repeat", times); }
		}
		bool yoyo = tw->GetYoyo();
		ImGui::SameLine();
		if (ImGui::Checkbox("There and back", &yoyo)) { if (playMode) tw->SetYoyo(yoyo); else set("yoyo", yoyo); }
		bool onStart = tw->GetPlayOnStart();
		if (ImGui::Checkbox("Play on start", &onStart)) { if (playMode) tw->SetPlayOnStart(onStart); else set("playOnStart", onStart); }
		bool realTime = tw->GetRealTime();
		ImGui::SameLine();
		if (ImGui::Checkbox("Real time", &realTime)) { if (playMode) tw->SetRealTime(realTime); else set("realTime", realTime); }
		if (ImGui::IsItemHovered()) ImGui::SetTooltip("Keeps moving while the game is paused (pause menus).\nOff: game time - it stops with the game.");

		if (!playMode && ImGui::SmallButton("Remove Tween")) pendingFoliageOp = { { "cmd", "remove_tween" }, { "id", goId }, { "index", (int)k } };
		ImGui::PopID();
	}
}

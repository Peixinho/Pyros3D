//============================================================================
// Name        : PyrosLuaUI.cpp
// Description : Screen-space UI - canvases, rects, images, text, buttons.
//
//               Deliberately narrow. A script's business with a UI is
//               finding an element by name and changing what it says or how
//               it looks; laying one out belongs in the editor, where the
//               result is visible. So there is a find, a handful of
//               setters, and no way to build a hierarchy from Lua at all.
//============================================================================

#ifdef LUA_BINDINGS

#include <Pyros3D/Utils/Bindings/PyrosLuaBindings.h>
#include <Pyros3D/Utils/Bindings/PyrosLuaHelpers.h>
#include <Pyros3D/Rendering/Components/UI/UICanvas.h>
#include <Pyros3D/Rendering/Components/UI/UIRect.h>
#include <Pyros3D/Rendering/Components/UI/UIImage.h>
#include <Pyros3D/Rendering/Components/UI/UIText.h>
#include <Pyros3D/Rendering/Components/UI/UIButton.h>
#include <Pyros3D/Rendering/Components/UI/UIToggle.h>
#include <Pyros3D/Rendering/Components/UI/UISlider.h>
#include <Pyros3D/Rendering/Components/UI/UIInput.h>
#include <Pyros3D/Rendering/Components/UI/UIList.h>
#include <Pyros3D/Rendering/Components/UI/UIDropdown.h>

namespace p3d {

	namespace {

		template <typename T>
		T* FindComponent(GameObject* go, const uint32 type)
		{
			if (!go) return NULL;
			const std::vector<std::shared_ptr<IComponent> > &cs = go->GetComponents();
			for (size_t i = 0; i < cs.size(); i++)
				if (cs[i] && cs[i]->GetComponentType() == type) return static_cast<T*>(cs[i].get());
			return NULL;
		}

		GameObject* FindByNameInSubtree(GameObject* node, const std::string &name)
		{
			if (!node) return NULL;
			if (node->GetName() == name) return node;
			const std::vector<std::shared_ptr<GameObject> > &kids = node->GetChildren();
			for (size_t i = 0; i < kids.size(); i++)
				if (GameObject* found = FindByNameInSubtree(kids[i].get(), name)) return found;
			return NULL;
		}

		// Every canvas in the scene, not just one: a game has a HUD and a
		// menu, and a script asking for "ScoreLabel" should not have to know
		// which of them it lives on.
		GameObject* UI_Find(SceneGraph* scene, const std::string &name)
		{
			if (!scene) return NULL;
			std::vector<UICanvas*> canvases = UICanvas::GetCanvasesOnScene(scene);
			for (size_t i = 0; i < canvases.size(); i++)
			{
				GameObject* owner = canvases[i]->GetOwner();
				if (!owner) continue;
				const std::vector<std::shared_ptr<GameObject> > &kids = owner->GetChildren();
				for (size_t k = 0; k < kids.size(); k++)
					if (GameObject* found = FindByNameInSubtree(kids[k].get(), name)) return found;
			}
			// A canvas is registered with its scene on the scene's next
			// update, and a script can ask before that: started as a scene
			// it loaded comes in, it found nothing, kept nil for every
			// element, and its interface stayed as it was drawn. So the
			// scene itself is walked for canvases not yet registered.
			struct Walk {
				static GameObject* In(GameObject* node, const std::string &name, const bool underCanvas)
				{
					if (!node) return NULL;
					const bool here = underCanvas || FindComponent<UICanvas>(node, ComponentType::UICanvas) != NULL;
					if (underCanvas && node->GetName() == name) return node;
					const std::vector<std::shared_ptr<GameObject> > &kids = node->GetChildren();
					for (size_t i = 0; i < kids.size(); i++)
						if (GameObject* found = In(kids[i].get(), name, here)) return found;
					return NULL;
				}
			};
			const std::vector<std::shared_ptr<GameObject> > roots = scene->GetAllGameObjectList();
			for (size_t i = 0; i < roots.size(); i++)
				if (GameObject* found = Walk::In(roots[i].get(), name, false)) return found;
			return NULL;
		}

		// A whole canvas shown or hidden - the game's HUD while a replay plays,
		// say. Its elements keep what each was given (hidden ones stay hidden
		// when it comes back), which ui.setVisible on every one of them would
		// not; and ui.find never answers the canvas itself. The scene is walked
		// rather than the registered canvases: those leave out a hidden one.
		bool UI_SetCanvasVisible(SceneGraph* scene, const std::string &name, const bool visible)
		{
			if (!scene) return false;
			struct Walk {
				static UICanvas* In(GameObject* node, const std::string &name)
				{
					if (!node) return NULL;
					if (node->GetName() == name)
						if (UICanvas* c = FindComponent<UICanvas>(node, ComponentType::UICanvas)) return c;
					const std::vector<std::shared_ptr<GameObject> > &kids = node->GetChildren();
					for (size_t i = 0; i < kids.size(); i++)
						if (UICanvas* found = In(kids[i].get(), name)) return found;
					return NULL;
				}
			};
			const std::vector<std::shared_ptr<GameObject> > roots = scene->GetAllGameObjectList();
			for (size_t i = 0; i < roots.size(); i++)
				if (UICanvas* c = Walk::In(roots[i].get(), name))
				{
					if (visible) c->Enable(); else c->Disable();
					return true;
				}
			return false;
		}

		void UI_SetText(GameObject* go, const std::string &text)
		{
			if (UIText* t = FindComponent<UIText>(go, ComponentType::UIText)) t->SetText(text);
		}
		std::string UI_GetText(GameObject* go)
		{
			UIText* t = FindComponent<UIText>(go, ComponentType::UIText);
			return t ? t->GetText() : std::string();
		}
		void UI_SetTextColor(GameObject* go, const Vec4 &c)
		{
			if (UIText* t = FindComponent<UIText>(go, ComponentType::UIText)) t->SetColor(c);
		}
		void UI_SetTint(GameObject* go, const Vec4 &c)
		{
			if (UIImage* i = FindComponent<UIImage>(go, ComponentType::UIImage)) i->SetTint(c);
		}

		// Show/hide is per-component-active rather than removing the object
		// from the scene: the layout stays solved, so showing it again costs
		// nothing and cannot lose its place.
		void UI_SetVisibleBelow(GameObject* go, bool visible);

		// The element's own visibility as well as its pictures and text: a
		// screen authored hidden (so that it is not drawn over the editor's
		// view of the scene) has `visible` off on its rect, the canvas skips
		// everything under it, and switching its images back on showed
		// nothing. Only the element asked for is touched that way; what is
		// under it keeps whatever each was given.
		void UI_SetVisible(GameObject* go, bool visible)
		{
			if (!go) return;
			if (UIRect* r = FindComponent<UIRect>(go, ComponentType::UIRect)) r->SetVisible(visible);
			UI_SetVisibleBelow(go, visible);
		}

		void UI_SetVisibleBelow(GameObject* go, bool visible)
		{
			if (!go) return;
			const std::vector<std::shared_ptr<IComponent> > &cs = go->GetComponents();
			for (size_t i = 0; i < cs.size(); i++)
			{
				if (!cs[i]) continue;
				const uint32 t = cs[i]->GetComponentType();
				if (t != ComponentType::UIImage && t != ComponentType::UIText) continue;
				if (visible) cs[i]->Enable(); else cs[i]->Disable();
			}
			const std::vector<std::shared_ptr<GameObject> > &kids = go->GetChildren();
			for (size_t i = 0; i < kids.size(); i++) UI_SetVisibleBelow(kids[i].get(), visible);
		}

		// A bar or a fill: 0..1 of its parent's width, by moving one anchor.
		// This is the single most common thing a HUD script does, and doing
		// it by hand means knowing that offsetMax is an inset.
		void UI_SetFill(GameObject* go, const f32 fraction)
		{
			UIRect* r = FindComponent<UIRect>(go, ComponentType::UIRect);
			if (!r) return;
			const f32 f = fraction < 0.f ? 0.f : (fraction > 1.f ? 1.f : fraction);
			r->SetAnchors(r->GetAnchorMin(), Vec2(f, r->GetAnchorMax().y));
		}

		// An image shown over only part of a sweep round its centre (a dial's arc): amount 0..1, from originDeg (0 to the
		// right, 90 up), sweepDeg long, clockwise - the last three kept from the call before when not given.
		void UI_SetRadialFill(GameObject* go, const f32 amount, sol::optional<f32> origin, sol::optional<f32> sweep, sol::optional<bool> clockwise)
		{
			UIImage* img = FindComponent<UIImage>(go, ComponentType::UIImage);
			if (!img) return;
			if (!origin && !sweep && !clockwise && img->HasRadialFill()) { img->SetFillAmount(amount); return; }
			img->SetRadialFill(amount, origin ? *origin : img->GetFillOrigin(), sweep ? *sweep : img->GetFillSweep(), clockwise ? *clockwise : img->GetFillClockwise());
		}
		void UI_ClearFill(GameObject* go)
		{
			if (UIImage* img = FindComponent<UIImage>(go, ComponentType::UIImage)) img->ClearFill();
		}

		// Where the element sits against its anchors: the same four numbers the
		// editor's rect shows (min x, min y, max x, max y). A script moves or
		// resizes an element by reading them once and writing them back shifted.
		std::tuple<f32, f32, f32, f32> UI_GetOffsets(GameObject* go)
		{
			UIRect* r = FindComponent<UIRect>(go, ComponentType::UIRect);
			if (!r) return std::make_tuple(0.f, 0.f, 0.f, 0.f);
			return std::make_tuple(r->GetOffsetMin().x, r->GetOffsetMin().y, r->GetOffsetMax().x, r->GetOffsetMax().y);
		}
		void UI_SetOffsets(GameObject* go, const f32 minX, const f32 minY, const f32 maxX, const f32 maxY)
		{
			UIRect* r = FindComponent<UIRect>(go, ComponentType::UIRect);
			if (r) r->SetOffsets(Vec2(minX, minY), Vec2(maxX, maxY));
		}

		void UI_SetInteractable(GameObject* go, bool on)
		{
			if (UIButton* b = FindComponent<UIButton>(go, ComponentType::UIButton)) b->SetInteractable(on);
		}
		// ---- the rest of the widget set ----
		// A script's business with a widget is its value: what the slider is
		// set to, what the player typed, which row they picked. Layout and
		// look stay in the editor, same as everything above.

		// Toggles and sliders both answer to a value, because a script
		// asking "what is this control set to" should not have to know which
		// kind it is. A toggle reads back 0 or 1.
		f32 UI_GetValue(GameObject* go)
		{
			if (UISlider* s = FindComponent<UISlider>(go, ComponentType::UISlider)) return s->GetValue();
			if (UIToggle* t = FindComponent<UIToggle>(go, ComponentType::UIToggle)) return t->GetValue() ? 1.f : 0.f;
			return 0.f;
		}
		void UI_SetValue(GameObject* go, const f32 value)
		{
			if (UISlider* s = FindComponent<UISlider>(go, ComponentType::UISlider)) { s->SetValue(value); return; }
			if (UIToggle* t = FindComponent<UIToggle>(go, ComponentType::UIToggle)) t->SetValue(value != 0.f);
		}
		void UI_SetRange(GameObject* go, const f32 minimum, const f32 maximum)
		{
			if (UISlider* s = FindComponent<UISlider>(go, ComponentType::UISlider)) s->SetRange(minimum, maximum);
		}

		// Fields, lists and dropdowns all have a selection or a value that
		// reads as text - again, so a script does not have to branch on the
		// kind of thing it found.
		std::string UI_GetValueText(GameObject* go)
		{
			if (UIInput* in = FindComponent<UIInput>(go, ComponentType::UIInput)) return in->GetText();
			if (UIList* l = FindComponent<UIList>(go, ComponentType::UIList)) return l->GetSelectedItem();
			if (UIDropdown* d = FindComponent<UIDropdown>(go, ComponentType::UIDropdown)) return d->GetSelectedOption();
			return std::string();
		}
		void UI_SetValueText(GameObject* go, const std::string &text)
		{
			if (UIInput* in = FindComponent<UIInput>(go, ComponentType::UIInput)) in->SetText(text);
		}

		int32 UI_GetSelected(GameObject* go)
		{
			if (UIList* l = FindComponent<UIList>(go, ComponentType::UIList)) return l->GetSelected();
			if (UIDropdown* d = FindComponent<UIDropdown>(go, ComponentType::UIDropdown)) return d->GetSelected();
			return -1;
		}
		void UI_SetSelected(GameObject* go, const int32 index)
		{
			if (UIList* l = FindComponent<UIList>(go, ComponentType::UIList)) { l->SetSelected(index); return; }
			if (UIDropdown* d = FindComponent<UIDropdown>(go, ComponentType::UIDropdown)) d->SetSelected(index);
		}

		// The contents of a list or a dropdown, as a Lua array. This is the
		// one place a script legitimately builds part of a UI: a list of
		// save games or servers is not something the editor can author.
		void UI_SetItems(GameObject* go, sol::table items)
		{
			std::vector<std::string> values;
			for (size_t i = 1; i <= items.size(); i++)
			{
				sol::optional<std::string> v = items[i];
				if (v) values.push_back(*v);
			}
			if (UIList* l = FindComponent<UIList>(go, ComponentType::UIList)) { l->SetItems(values); return; }
			if (UIDropdown* d = FindComponent<UIDropdown>(go, ComponentType::UIDropdown)) d->SetOptions(values);
		}
		sol::table UI_GetItems(GameObject* go, sol::this_state ts)
		{
			sol::state_view lua(ts);
			sol::table out = lua.create_table();
			const std::vector<std::string>* values = NULL;
			if (UIList* l = FindComponent<UIList>(go, ComponentType::UIList)) values = &l->GetItems();
			else if (UIDropdown* d = FindComponent<UIDropdown>(go, ComponentType::UIDropdown)) values = &d->GetOptions();
			if (values)
				for (size_t i = 0; i < values->size(); i++) out[i + 1] = (*values)[i];
			return out;
		}

		void UI_SetExpanded(GameObject* go, const bool on)
		{
			if (UIDropdown* d = FindComponent<UIDropdown>(go, ComponentType::UIDropdown)) d->SetExpanded(on);
		}

		// Text typed by the player, and the keys a field or a list wants.
		// Both go to whatever has focus, which is the canvas's business.
		void UI_Type(SceneGraph* scene, const std::string &utf8)
		{
			if (!scene) return;
			std::vector<UICanvas*> canvases = UICanvas::GetCanvasesOnScene(scene);
			for (size_t i = canvases.size(); i > 0; i--)
				if (canvases[i - 1]->GetFocused()) { canvases[i - 1]->UpdateText(utf8); return; }
		}
		bool UI_Key(SceneGraph* scene, const uint32 key)
		{
			if (!scene) return false;
			std::vector<UICanvas*> canvases = UICanvas::GetCanvasesOnScene(scene);
			for (size_t i = canvases.size(); i > 0; i--)
				if (canvases[i - 1]->GetFocused()) return canvases[i - 1]->UpdateKey(key);
			return false;
		}
		void UI_Scroll(SceneGraph* scene, const f32 x, const f32 y, const f32 delta)
		{
			if (!scene) return;
			std::vector<UICanvas*> canvases = UICanvas::GetCanvasesOnScene(scene);
			for (size_t i = canvases.size(); i > 0; i--)
			{
				const UIRectValue &r = canvases[i - 1]->GetCanvasRect();
				if (r.width <= 0.f || r.height <= 0.f) continue;
				canvases[i - 1]->UpdateScroll(Vec2(x, y), delta);
				return;
			}
		}

		// What changed this frame, as {name, event} pairs - the polling half
		// of the onChange handlers, for a script that would rather ask than
		// be called. Names, not pointers, for the same reason UI_UpdateInput
		// returns one.
		sol::table UI_Events(SceneGraph* scene, sol::this_state ts)
		{
			sol::state_view lua(ts);
			sol::table out = lua.create_table();
			if (!scene) return out;
			std::vector<UICanvas*> canvases = UICanvas::GetCanvasesOnScene(scene);
			uint32 n = 1;
			for (size_t i = 0; i < canvases.size(); i++)
			{
				const std::vector<UICanvas::WidgetEvent> &events = canvases[i]->GetEvents();
				for (size_t e = 0; e < events.size(); e++)
				{
					if (!events[e].node) continue;
					sol::table entry = lua.create_table();
					entry["element"] = events[e].node->GetName();
					entry["changed"] = (events[e].flags & UIEventFlag::Changed) != 0;
					entry["clicked"] = (events[e].flags & UIEventFlag::Clicked) != 0;
					entry["submitted"] = (events[e].flags & UIEventFlag::Submitted) != 0;
					out[n++] = entry;
				}
			}
			return out;
		}

		bool UI_WasClicked(GameObject* go)
		{
			UIButton* b = FindComponent<UIButton>(go, ComponentType::UIButton);
			return b ? b->ConsumeClicked() : false;
		}
	}

	namespace {
		// Pointer-in, name-out. Lua has no use for a GameObject* it cannot do
		// anything with, and the name is what a script already thinks in.
		std::string UI_UpdateInput(SceneGraph* scene, const f32 x, const f32 y, const bool down)
		{
			if (!scene) return std::string();
			std::vector<UICanvas*> canvases = UICanvas::GetCanvasesOnScene(scene);
			// Topmost canvas first, so a menu over a HUD swallows the click
			// rather than both acting on it.
			for (size_t i = canvases.size(); i > 0; i--)
			{
				const UIRectValue &r = canvases[i - 1]->GetCanvasRect();
				if (r.width <= 0.f || r.height <= 0.f) continue;
				if (GameObject* hit = canvases[i - 1]->UpdateInput(Vec2(x, y), down))
					return hit->GetName();
			}
			return std::string();
		}

		// Direction in canvas space: up is (0, -1). Returns the newly focused
		// element's name, or "" when nothing moved.
		std::string UI_MoveFocus(SceneGraph* scene, const f32 dx, const f32 dy)
		{
			if (!scene) return std::string();
			std::vector<UICanvas*> canvases = UICanvas::GetCanvasesOnScene(scene);
			// Topmost canvas takes navigation, for the same reason it takes
			// the pointer: a pause menu over a HUD owns the input.
			for (size_t i = canvases.size(); i > 0; i--)
				if (GameObject* go = canvases[i - 1]->MoveFocus(Vec2(dx, dy)))
					return go->GetName();
			return std::string();
		}

		std::string UI_FocusFirst(SceneGraph* scene)
		{
			if (!scene) return std::string();
			std::vector<UICanvas*> canvases = UICanvas::GetCanvasesOnScene(scene);
			for (size_t i = canvases.size(); i > 0; i--)
				if (GameObject* go = canvases[i - 1]->FocusFirst())
					return go->GetName();
			return std::string();
		}

		std::string UI_ActivateFocused(SceneGraph* scene)
		{
			if (!scene) return std::string();
			std::vector<UICanvas*> canvases = UICanvas::GetCanvasesOnScene(scene);
			for (size_t i = canvases.size(); i > 0; i--)
				if (GameObject* go = canvases[i - 1]->ActivateFocused())
					return go->GetName();
			return std::string();
		}

		void UI_ClearFocus(SceneGraph* scene)
		{
			if (!scene) return;
			std::vector<UICanvas*> canvases = UICanvas::GetCanvasesOnScene(scene);
			for (size_t i = 0; i < canvases.size(); i++) canvases[i]->ClearFocus();
		}

		Vec2 UI_ScreenToCanvas(SceneGraph* scene, const f32 x, const f32 y,
			const f32 screenWidth, const f32 screenHeight)
		{
			if (!scene || screenWidth <= 0.f || screenHeight <= 0.f) return Vec2(x, y);
			std::vector<UICanvas*> canvases = UICanvas::GetCanvasesOnScene(scene);
			if (canvases.empty()) return Vec2(x, y);
			const UIRectValue &r = canvases.back()->GetCanvasRect();
			return Vec2(x / screenWidth * r.width, y / screenHeight * r.height);
		}
	}

	namespace {
		// Every place on the canvas that is being pressed now: each finger,
		// and the pointer while its button is held (a mouse, and in the
		// editor's viewport the only one there is). id -1 is the pointer.
		struct Press { int64 id; Vec2 at; bool began; };
		void Presses(SceneGraph* scene, std::vector<Press> &out)
		{
			out.clear();
			if (!scene) return;
			std::vector<UICanvas*> canvases = UICanvas::GetCanvasesOnScene(scene);
			if (canvases.empty()) return;
			UICanvas* canvas = canvases.back();
			const UIRectValue &r = canvas->GetCanvasRect();
			const Vec2 &screen = canvas->GetSolvedScreenSize();
			const std::vector<InputManager::Touch> &touches = InputManager::GetTouches();
			if (screen.x > 0.f && screen.y > 0.f)
				for (size_t i = 0; i < touches.size(); i++)
				{
					if (touches[i].ended) continue;
					Press p;
					p.id = touches[i].id;
					p.at = Vec2(touches[i].position.x / screen.x * r.width, touches[i].position.y / screen.y * r.height);
					p.began = touches[i].began;
					out.push_back(p);
				}
			// (with a finger down the pointer is that finger again)
			if (out.empty() && canvas->IsPointerDown() && canvas->IsPointerInside())
			{
				Press p;
				p.id = -1;
				p.at = canvas->GetPointer();
				p.began = false;
				out.push_back(p);
			}
		}
		bool Inside(GameObject* go, const Vec2 &at)
		{
			UIRect* r = FindComponent<UIRect>(go, ComponentType::UIRect);
			if (!r) return false;
			const UIRectValue &v = r->GetRect();
			return at.x >= v.x && at.x <= v.x + v.width && at.y >= v.y && at.y <= v.y + v.height;
		}
		// Which press each stick is following: the one that came down on it,
		// for as long as it stays down - wherever it has been dragged to.
		std::map<GameObject*, int64> &StickOwners()
		{
			static std::map<GameObject*, int64> owners;
			return owners;
		}
	}

	void RegisterLuaUI(sol::state* lua)
	{
		sol::table ui = lua->create_named_table("ui");
		ui.set_function("updateInput", &UI_UpdateInput);
		ui.set_function("screenToCanvas", &UI_ScreenToCanvas);
		ui.set_function("moveFocus", &UI_MoveFocus);
		ui.set_function("focusFirst", &UI_FocusFirst);
		ui.set_function("activateFocused", &UI_ActivateFocused);
		ui.set_function("clearFocus", &UI_ClearFocus);
		ui.set_function("find", &UI_Find);
		ui.set_function("setText", &UI_SetText);
		ui.set_function("getText", &UI_GetText);
		ui.set_function("setTextColor", &UI_SetTextColor);
		ui.set_function("setTint", &UI_SetTint);
		ui.set_function("getTint", [](GameObject* go) {
			UIImage* im = FindComponent<UIImage>(go, ComponentType::UIImage);
			return im ? im->GetTint() : Vec4(1.f, 1.f, 1.f, 1.f);
		});
		ui.set_function("setVisible", &UI_SetVisible);
		ui.set_function("setCanvasVisible", &UI_SetCanvasVisible);
		ui.set_function("setFill", &UI_SetFill);
		ui.set_function("setRadialFill", &UI_SetRadialFill);
		ui.set_function("clearFill", &UI_ClearFill);
		ui.set_function("getOffsets", &UI_GetOffsets);
		ui.set_function("setOffsets", &UI_SetOffsets);
		ui.set_function("setInteractable", &UI_SetInteractable);
		// Polled as an alternative to the button's onClick handler, for a
		// script that would rather ask than be called.
		ui.set_function("wasClicked", &UI_WasClicked);
		// x, y, width, height = ui.rect(go): where the element is on the
		// canvas, as last solved. What lets a script hit-test against a
		// layout authored in the editor instead of carrying a copy of it.
		ui.set_function("rect", [](GameObject* go) {
			UIRect* r = FindComponent<UIRect>(go, ComponentType::UIRect);
			if (!r) return std::make_tuple(0.f, 0.f, 0.f, 0.f);
			const UIRectValue &v = r->GetRect();
			return std::make_tuple(v.x, v.y, v.width, v.height);
		});
		// ui.setTexture(go, texture): what the element's image shows - a
		// render target as readily as a file, which is how a view of the
		// world (a character preview, a minimap) gets into the UI. nil
		// goes back to a plain tinted rectangle.
		ui.set_function("setTexture", [](GameObject* go, sol::optional<std::shared_ptr<Texture> > texture) {
			UIImage* im = FindComponent<UIImage>(go, ComponentType::UIImage);
			if (!im) return false;
			im->SetTexture(texture ? *texture : std::shared_ptr<Texture>());
			return true;
		});
		// ui.setCover(element, on): the picture keeps its shape and fills its place, cut at the edges, not stretched
		ui.set_function("setCover", [](GameObject* go, bool on) {
			UIImage* im = FindComponent<UIImage>(go, ComponentType::UIImage);
			if (!im) return false;
			im->SetCover(on);
			return true;
		});
		// x, y, inside = ui.pointer(scene): where the pointer is on the canvas,
		// as the widgets were last told - right in the editor's viewport and
		// in a built game alike, which getMousePosition() is not.
		// ui.isHeld(scene, go): something is pressing on the element now - any
		// finger, or the pointer. What an on-screen button is asked: two
		// thumbs hold two of them at once, which the pointer alone cannot say.
		ui.set_function("isHeld", [](SceneGraph* scene, GameObject* go) {
			if (!go) return false;
			std::vector<Press> presses;
			Presses(scene, presses);
			for (size_t i = 0; i < presses.size(); i++)
				if (Inside(go, presses[i].at)) return true;
			return false;
		});
		// x, y, held = ui.stick(scene, go): the element as a thumb stick. The
		// press that came down on it is followed until it lifts; x and y
		// are how far it is from the element's middle, -1 to 1, up positive.
		ui.set_function("stick", [](SceneGraph* scene, GameObject* go) {
			UIRect* rect = FindComponent<UIRect>(go, ComponentType::UIRect);
			if (!rect) return std::make_tuple(0.f, 0.f, false);
			std::vector<Press> presses;
			Presses(scene, presses);
			std::map<GameObject*, int64> &owners = StickOwners();
			std::map<GameObject*, int64>::iterator own = owners.find(go);
			const Press* mine = NULL;
			if (own != owners.end())
				for (size_t i = 0; i < presses.size() && !mine; i++)
					if (presses[i].id == own->second) mine = &presses[i];
			if (!mine)
			{
				if (own != owners.end()) owners.erase(own);
				for (size_t i = 0; i < presses.size() && !mine; i++)
					if (Inside(go, presses[i].at)) { mine = &presses[i]; owners[go] = presses[i].id; }
			}
			if (!mine) return std::make_tuple(0.f, 0.f, false);
			const UIRectValue &v = rect->GetRect();
			f32 x = (mine->at.x - (v.x + v.width * 0.5f)) / (v.width * 0.5f);
			f32 y = -(mine->at.y - (v.y + v.height * 0.5f)) / (v.height * 0.5f);
			const f32 len = sqrtf(x * x + y * y);
			if (len > 1.f) { x /= len; y /= len; }
			return std::make_tuple(x, y, true);
		});
		ui.set_function("pointer", [](SceneGraph* scene) {
			if (scene)
			{
				std::vector<UICanvas*> canvases = UICanvas::GetCanvasesOnScene(scene);
				if (!canvases.empty())
				{
					const Vec2 &p = canvases.back()->GetPointer();
					return std::make_tuple(p.x, p.y, canvases.back()->IsPointerInside());
				}
			}
			return std::make_tuple(0.f, 0.f, false);
		});

		// The rest of the widget set. Values first, because that is what a
		// script actually wants from a control.
		ui.set_function("getValue", &UI_GetValue);
		ui.set_function("setValue", &UI_SetValue);
		ui.set_function("setRange", &UI_SetRange);
		ui.set_function("getValueText", &UI_GetValueText);
		ui.set_function("setValueText", &UI_SetValueText);
		ui.set_function("getSelected", &UI_GetSelected);
		ui.set_function("setSelected", &UI_SetSelected);
		ui.set_function("getItems", &UI_GetItems);
		ui.set_function("setItems", &UI_SetItems);
		ui.set_function("setExpanded", &UI_SetExpanded);
		ui.set_function("type", &UI_Type);
		ui.set_function("key", &UI_Key);
		ui.set_function("scroll", &UI_Scroll);
		ui.set_function("events", &UI_Events);

		// The keys a widget understands, so a script naming one does not
		// have to know what number the engine gave it.
		sol::table keys = lua->create_table();
		keys["backspace"] = (uint32)UIKey::Backspace;
		keys["del"] = (uint32)UIKey::Delete;
		keys["left"] = (uint32)UIKey::Left;
		keys["right"] = (uint32)UIKey::Right;
		keys["up"] = (uint32)UIKey::Up;
		keys["down"] = (uint32)UIKey::Down;
		keys["home"] = (uint32)UIKey::Home;
		keys["last"] = (uint32)UIKey::End;
		keys["enter"] = (uint32)UIKey::Enter;
		keys["escape"] = (uint32)UIKey::Escape;
		keys["tab"] = (uint32)UIKey::Tab;
		ui["keys"] = keys;
	}

};

#endif

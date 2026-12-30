/**************************************************************************/
/*  display_server_switch.cpp                                             */
/**************************************************************************/

#include "display_server_switch.h"

#include "core/config/project_settings.h"
#include "core/io/dir_access.h"
#include "core/os/os.h"

#include <malloc.h>
#include <stdio.h>
#include <unistd.h>
#include "main/performance.h"
#include "os_switch.h"
#include "switch_clocks.h"
#include "switch_keymap.h"
#include "core/templates/local_vector.h"
#include "scene/gui/line_edit.h"
#include "scene/gui/text_edit.h"
#include "scene/main/scene_tree.h"
#include "scene/main/window.h"
#include "servers/display/native_menu.h"
#include "servers/rendering/rendering_server.h"

#ifdef GLES3_ENABLED
#include "drivers/gles3/rasterizer_gles3.h"
#endif

#ifdef RD_ENABLED
#include "servers/rendering/renderer_rd/renderer_compositor_rd.h"
#endif

#ifdef DEKO3D_ENABLED
#include "drivers/deko3d/rendering_context_driver_deko3d.h"
#endif

#ifdef VULKAN_ENABLED
#include "rendering_context_driver_vulkan_switch.h"
#endif

static ObjectID window_attached_instance_id;

Vector<String> DisplayServerSwitch::get_rendering_drivers_func() {
	Vector<String> drivers;
#ifdef GLES3_ENABLED
	drivers.push_back("opengl3");
#endif
#ifdef DEKO3D_ENABLED
	drivers.push_back("deko3d");
#endif
#ifdef VULKAN_ENABLED
	drivers.push_back("vulkan");
#endif
	return drivers;
}

DisplayServer *DisplayServerSwitch::create_func(const String &p_rendering_driver, DisplayServerEnums::WindowMode p_mode, DisplayServerEnums::VSyncMode p_vsync_mode, uint32_t p_flags, const Vector2i *p_position, const Vector2i &p_resolution, int p_screen, DisplayServerEnums::Context p_context, int64_t p_parent_window, Error &r_error) {
	DisplayServer *ds = memnew(DisplayServerSwitch(p_rendering_driver, p_mode, p_vsync_mode, p_flags, p_resolution, r_error));
	if (r_error != OK) {
		memdelete(ds);
		ERR_FAIL_V_MSG(nullptr, "Can't create the Switch display server.");
	}
	return ds;
}

void DisplayServerSwitch::register_switch_driver() {
	register_create_function("switch", create_func, get_rendering_drivers_func);
}

void DisplayServerSwitch::_dispatch_input_events(const Ref<InputEvent> &p_event) {
	static_cast<DisplayServerSwitch *>(get_singleton())->_dispatch_input_event(p_event);
}

// --- Text input: the system keyboard ------------------------------------------

// Shows the Switch keyboard (blocks until it closes). True with r_text on OK.
static bool _switch_keyboard(const String &p_header, const String &p_guide, const String &p_initial, int p_type, int p_max_length, bool p_multiline, bool p_secret, String &r_text) {
	SwkbdConfig kbd;
	if (R_FAILED(swkbdCreate(&kbd, 0))) {
		return false;
	}
	if (p_secret || p_type == DisplayServerEnums::KEYBOARD_TYPE_PASSWORD) {
		swkbdConfigMakePresetPassword(&kbd);
	} else {
		swkbdConfigMakePresetDefault(&kbd);
	}
	if (p_type == DisplayServerEnums::KEYBOARD_TYPE_NUMBER || p_type == DisplayServerEnums::KEYBOARD_TYPE_NUMBER_DECIMAL || p_type == DisplayServerEnums::KEYBOARD_TYPE_PHONE) {
		swkbdConfigSetType(&kbd, SwkbdType_NumPad);
		if (p_type == DisplayServerEnums::KEYBOARD_TYPE_NUMBER_DECIMAL) {
			swkbdConfigSetLeftOptionalSymbolKey(&kbd, ".");
		}
	}
	if (p_multiline) {
		swkbdConfigSetTextDrawType(&kbd, SwkbdTextDrawType_Box);
	}
	if (!p_header.is_empty()) {
		swkbdConfigSetHeaderText(&kbd, p_header.utf8().get_data());
	}
	if (!p_guide.is_empty()) {
		swkbdConfigSetGuideText(&kbd, p_guide.utf8().get_data());
	}
	swkbdConfigSetInitialText(&kbd, p_initial.utf8().get_data());
	const int max_chars = p_max_length > 0 ? MIN(p_max_length, 2000) : (p_multiline ? 2000 : 500);
	swkbdConfigSetStringLenMax(&kbd, max_chars);
	LocalVector<char> out;
	out.resize(max_chars * 4 + 1); // UTF-8.
	memset(out.ptr(), 0, out.size());
	const Result rc = swkbdShow(&kbd, out.ptr(), out.size());
	swkbdClose(&kbd);
	if (R_FAILED(rc)) {
		return false; // Cancelled.
	}
	r_text = String::utf8(out.ptr());
	return true;
}

// The LineEdit/TextEdit being edited in this viewport, if any.
static Control *_switch_text_field_in(const Viewport *p_viewport) {
	Control *c = p_viewport->gui_get_focus_owner();
	if (!c || !c->is_visible_in_tree()) {
		return nullptr;
	}
	if (LineEdit *le = Object::cast_to<LineEdit>(c)) {
		return le->is_editable() ? c : nullptr;
	}
	if (TextEdit *te = Object::cast_to<TextEdit>(c)) {
		return te->is_editable() ? c : nullptr;
	}
	return nullptr;
}

// The same for the whole game: the main window first, then the others. Each viewport has a
// focus of its own, and menus are also drawn in one of theirs (popups, screens in a 3D scene).
static Control *_switch_focused_text_field() {
	SceneTree *tree = SceneTree::get_singleton();
	Window *root = tree ? tree->get_root() : nullptr;
	if (!root) {
		return nullptr;
	}
	if (Control *c = _switch_text_field_in(root)) {
		return c;
	}
	for (Node *node : tree->get_nodes_in_group(SNAME("_viewports"))) {
		const Viewport *viewport = Object::cast_to<Viewport>(node);
		if (!viewport || viewport == root) {
			continue;
		}
		const Window *window = Object::cast_to<Window>(node);
		if (window && !window->is_visible()) {
			continue;
		}
		Control *c = _switch_text_field_in(viewport);
		const LineEdit *le = Object::cast_to<LineEdit>(c);
		if (c && (!le || le->is_editing())) { // Not one that only kept the focus.
			return c;
		}
	}
	return nullptr;
}

// What closed the keyboard (a touch or button on its OK) is not meant for the game.
void DisplayServerSwitch::_text_input_closed() {
	vk_requested = false;
	touch_ignored = true;
	if (joypad) {
		joypad->ignore_held_buttons();
	}
}

void DisplayServerSwitch::_process_text_input() {
	Control *field = _switch_focused_text_field();
	if (joypad) {
		vk_requested |= joypad->take_minus_press() && field;
		joypad->text_input_active = field != nullptr;
	}
	// A tap on a field asks twice, when the finger goes down and when it is lifted: open once,
	// a moment after the second.
	frames_without_touch = last_touch_state.count > 0 ? 0 : MIN(frames_without_touch + 1, 100);
	if (!vk_requested || (field && frames_without_touch < 3)) {
		return;
	}
	vk_requested = false;
	if (!field) {
		return;
	}
	LineEdit *le = Object::cast_to<LineEdit>(field);
	TextEdit *te = Object::cast_to<TextEdit>(field);
	String text;
	const bool ok = le ? _switch_keyboard(String(), le->get_placeholder(), le->get_text(), (int)le->get_virtual_keyboard_type(), le->get_max_length(), false, le->is_secret(), text)
					   : _switch_keyboard(String(), te->get_placeholder(), te->get_text(), DisplayServerEnums::KEYBOARD_TYPE_MULTILINE, 0, true, false, text);
	_text_input_closed();
	if (!ok) {
		return;
	}
	if (le) {
		// As if typed and confirmed with Enter.
		le->set_text(text);
		le->set_caret_column(le->get_text().length());
		le->emit_signal(SNAME("text_changed"), le->get_text());
		le->emit_signal(SNAME("text_submitted"), le->get_text());
	} else {
		te->set_text(text);
		const int last = MAX(te->get_line_count() - 1, 0);
		te->set_caret_line(last);
		te->set_caret_column(te->get_line(last).length());
		te->emit_signal(SNAME("text_changed"));
	}
	vk_requested = false; // LineEdit.clear() asks too, and chats call it once a line is sent.
}

Error DisplayServerSwitch::dialog_input_text(String p_title, String p_description, String p_partial, const Callable &p_callback) {
	String text;
	if (!_switch_keyboard(p_title, p_description, p_partial, DisplayServerEnums::KEYBOARD_TYPE_DEFAULT, 0, false, false, text)) {
		text = p_partial; // Cancelled: as a desktop dialog's Cancel, keep the text it had.
	}
	_text_input_closed();
	if (p_callback.is_valid()) {
		p_callback.call_deferred(text);
	}
	return OK;
}

void DisplayServerSwitch::_dispatch_input_event(const Ref<InputEvent> &p_event) {
	if (input_event_callback.is_valid()) {
		input_event_callback.call(p_event);
	}
}

bool DisplayServerSwitch::has_feature(DisplayServerEnums::Feature p_feature) const {
	switch (p_feature) {
		case DisplayServerEnums::FEATURE_TOUCHSCREEN:
		case DisplayServerEnums::FEATURE_VIRTUAL_KEYBOARD:
		case DisplayServerEnums::FEATURE_NATIVE_DIALOG_INPUT:
			return true;
		default:
			return false;
	}
}

Vector<DisplayServerEnums::WindowID> DisplayServerSwitch::get_window_list() const {
	Vector<DisplayServerEnums::WindowID> list;
	list.push_back(DisplayServerEnums::MAIN_WINDOW_ID);
	return list;
}

void DisplayServerSwitch::window_attach_instance_id(ObjectID p_instance, DisplayServerEnums::WindowID p_window) {
	window_attached_instance_id = p_instance;
}

ObjectID DisplayServerSwitch::window_get_attached_instance_id(DisplayServerEnums::WindowID p_window) const {
	return window_attached_instance_id;
}

void DisplayServerSwitch::window_set_vsync_mode(DisplayServerEnums::VSyncMode p_vsync_mode, DisplayServerEnums::WindowID p_window) {
#ifdef GLES3_ENABLED
	if (gl_manager) {
		gl_manager->set_use_vsync(p_vsync_mode != DisplayServerEnums::VSYNC_DISABLED);
	}
#endif
#ifdef RD_ENABLED
	if (rendering_context) {
		rendering_context->window_set_vsync_mode(p_window, p_vsync_mode);
	}
#endif
}

DisplayServerEnums::VSyncMode DisplayServerSwitch::window_get_vsync_mode(DisplayServerEnums::WindowID p_window) const {
#ifdef RD_ENABLED
	if (rendering_context) {
		return rendering_context->window_get_vsync_mode(p_window);
	}
#endif
	return DisplayServerEnums::VSYNC_ENABLED;
}

int64_t DisplayServerSwitch::window_get_native_handle(DisplayServerEnums::HandleType p_handle_type, DisplayServerEnums::WindowID p_window) const {
	switch (p_handle_type) {
		case DisplayServerEnums::WINDOW_HANDLE:
			return (int64_t)(uintptr_t)nwindowGetDefault();
		default:
			return 0;
	}
}

void DisplayServerSwitch::_process_touch() {
	HidTouchScreenState state = {};
	if (!hidGetTouchScreenStates(&state, 1)) {
		return;
	}
	if (touch_ignored) { // Until all fingers are lifted.
		touch_ignored = state.count > 0;
		state.count = 0;
	}

	Input *input = Input::get_singleton();

	int touch_index[16];
	uint32_t used = 0;
	state.count = CLAMP(state.count, 0, 16);
	for (s32 i = 0; i < state.count; i++) {
		touch_index[i] = -1;
		for (s32 j = 0; j < last_touch_state.count; j++) {
			if (last_touch_state.touches[j].finger_id == state.touches[i].finger_id) {
				touch_index[i] = last_touch_index[j];
				used |= 1u << touch_index[i];
				break;
			}
		}
	}

	// Releases, first: a new finger may get the same index.
	for (s32 j = 0; j < last_touch_state.count; j++) {
		const HidTouchState &old_touch = last_touch_state.touches[j];
		bool still_down = false;
		for (s32 i = 0; i < state.count; i++) {
			if (state.touches[i].finger_id == old_touch.finger_id) {
				still_down = true;
				break;
			}
		}
		if (!still_down) {
			Ref<InputEventScreenTouch> ev;
			ev.instantiate();
			ev->set_index(last_touch_index[j]);
			ev->set_position(Vector2(old_touch.x, old_touch.y));
			ev->set_pressed(false);
			input->parse_input_event(ev);
		}
	}

	// Presses and drags.
	for (s32 i = 0; i < state.count; i++) {
		const HidTouchState &touch = state.touches[i];
		Vector2 pos(touch.x, touch.y);

		bool was_down = false;
		Vector2 old_pos;
		for (s32 j = 0; j < last_touch_state.count; j++) {
			if (last_touch_state.touches[j].finger_id == touch.finger_id) {
				was_down = true;
				old_pos = Vector2(last_touch_state.touches[j].x, last_touch_state.touches[j].y);
				break;
			}
		}

		if (!was_down) {
			touch_index[i] = 0;
			while (used & (1u << touch_index[i])) {
				touch_index[i]++;
			}
			used |= 1u << touch_index[i];
			Ref<InputEventScreenTouch> ev;
			ev.instantiate();
			ev->set_index(touch_index[i]);
			ev->set_position(pos);
			ev->set_pressed(true);
			input->parse_input_event(ev);
		} else if (old_pos != pos) {
			Ref<InputEventScreenDrag> ev;
			ev.instantiate();
			ev->set_index(touch_index[i]);
			ev->set_position(pos);
			ev->set_relative(pos - old_pos);
			ev->set_relative_screen_position(pos - old_pos);
			input->parse_input_event(ev);
		}
	}

	last_touch_state = state;
	for (s32 i = 0; i < state.count; i++) {
		last_touch_index[i] = touch_index[i];
	}
}

Point2i DisplayServerSwitch::mouse_get_position() const {
	return switch_keymap_mouse_position();
}

BitField<MouseButtonMask> DisplayServerSwitch::mouse_get_button_state() const {
	return switch_keymap_mouse_buttons();
}

// --switch-perf: where the memory goes.
extern "C" uint64_t switch_gpu_memory_bytes(void); // switch_gpu_memory.c
extern "C" uint32_t switch_gpu_memory_maps(void);
#ifdef VULKAN_ENABLED
void switch_vulkan_memory(uint64_t *r_blocks, uint64_t *r_used); // rendering_device_driver_vulkan.cpp
#endif

static void _log_memory() {
	const double mb = 1048576.0;
	RenderingServer *rs = RenderingServer::get_singleton();
	String line = vformat("[mem] gpu %.1f MB in %d maps | textures %.1f MB | buffers %.1f MB",
			switch_gpu_memory_bytes() / mb, (int)switch_gpu_memory_maps(),
			rs->get_rendering_info(RenderingServerEnums::RENDERING_INFO_TEXTURE_MEM_USED) / mb,
			rs->get_rendering_info(RenderingServerEnums::RENDERING_INFO_BUFFER_MEM_USED) / mb);
#ifdef VULKAN_ENABLED
	uint64_t blocks, used;
	switch_vulkan_memory(&blocks, &used);
	if (blocks) {
		line += vformat(" | vulkan blocks %.1f MB, used %.1f MB", blocks / mb, used / mb);
	}
#endif
	// Walks the whole heap, a visible hitch with a big game: once a minute only.
	static int count = 0;
	if (count++ % 12 == 6) {
		const struct mallinfo info = mallinfo();
		line += vformat(" | heap in use %.1f MB, free inside %.1f MB", (double)(size_t)info.uordblks / mb, (double)(size_t)info.fordblks / mb);
	}
	print_line(line);
}

void DisplayServerSwitch::process_events() {
	if (joypad) {
		joypad->process();
	}
	_process_touch();
	_process_text_input();
	Input::get_singleton()->flush_buffered_events();

	// If boost clocks were requested, re-apply them when the console
	// docks/undocks (the OS resets clocks on mode transitions).
	static int last_mode = -1;
	int mode = appletGetOperationMode();
	if (mode != last_mode) {
		if (last_mode != -1 && switch_clocks_boost_enabled()) {
			switch_clocks_apply(mode == AppletOperationMode_Console);
		}
		last_mode = mode;
	}
	// Boost lost on sleep/resume, auto-sleep during long shader compiles.
	switch_clocks_poll(mode == AppletOperationMode_Console);

	// --switch-perf: periodic frame-cost breakdown for diagnosing whether a
	// game is limited by scripts, physics, or rendering submission.
	OS_Switch *os = static_cast<OS_Switch *>(OS::get_singleton());
	if (os->perf_logging) {
		static uint64_t last_report = 0;
		uint64_t now = OS::get_singleton()->get_ticks_usec();
		if (now - last_report > 5000000) {
			last_report = now;
			Performance *perf = Performance::get_singleton();
			// How far the heap has grown. Not mallinfo(): it walks the whole heap, which is a
			// visible hitch with a big game.
			extern char *fake_heap_start;
			const uint64_t heap_grown = (uint64_t)((char *)sbrk(0) - fake_heap_start);
			print_line(vformat("[perf] %d fps | gpu %d MHz | process %.1f ms | physics %.1f ms | draw calls %d | objects %d | nodes %d | active 3D bodies %d | video mem %.1f MB | heap %.1f MB",
					(int)perf->get_monitor(Performance::TIME_FPS),
					(int)switch_clocks_get_gpu_mhz(),
					perf->get_monitor(Performance::TIME_PROCESS) * 1000.0,
					perf->get_monitor(Performance::TIME_PHYSICS_PROCESS) * 1000.0,
					(int)RenderingServer::get_singleton()->get_rendering_info(RenderingServerEnums::RENDERING_INFO_TOTAL_DRAW_CALLS_IN_FRAME),
					(int)perf->get_monitor(Performance::OBJECT_COUNT),
					(int)perf->get_monitor(Performance::OBJECT_NODE_COUNT),
					(int)perf->get_monitor(Performance::PHYSICS_3D_ACTIVE_OBJECTS),
					perf->get_monitor(Performance::RENDER_VIDEO_MEM_USED) / 1048576.0,
					(double)heap_grown / 1048576.0));
			_log_memory();
		}
	}
}

// Games size their interface by this (small screen: phone layout, bigger text). 236 is the
// console's own 6.2" screen; docked, a TV counts as a desktop monitor. --switch-dpi=<n>
// overrides both.
int DisplayServerSwitch::screen_get_dpi(int p_screen) const {
	const int forced = static_cast<OS_Switch *>(OS::get_singleton())->forced_dpi;
	if (forced > 0) {
		return forced;
	}
	return appletGetOperationMode() == AppletOperationMode_Console ? 96 : 236;
}

void DisplayServerSwitch::release_rendering_thread() {
#ifdef GLES3_ENABLED
	if (gl_manager) {
		gl_manager->release_current();
	}
#endif
}

void DisplayServerSwitch::swap_buffers() {
#ifdef GLES3_ENABLED
	if (gl_manager) {
		gl_manager->swap_buffers();
	}
#endif
}

DisplayServerSwitch::DisplayServerSwitch(const String &p_rendering_driver, DisplayServerEnums::WindowMode p_mode, DisplayServerEnums::VSyncMode p_vsync_mode, uint32_t p_flags, const Vector2i &p_resolution, Error &r_error) {
	r_error = ERR_UNAVAILABLE;

	native_menu = memnew(NativeMenu);

	String rendering_driver = p_rendering_driver;

#ifdef RD_ENABLED
	// The Mobile and Forward+ renderers, on deko3d or on Vulkan (Mesa NVK).
	if (rendering_driver == "deko3d" || rendering_driver == "vulkan") {
		Error err = ERR_UNAVAILABLE;
#ifdef DEKO3D_ENABLED
		if (rendering_driver == "deko3d") {
			rendering_context = memnew(RenderingContextDriverDeko3d);
			err = rendering_context->initialize();
			if (err == OK) {
				RenderingContextDriverDeko3d::WindowPlatformData wpd;
				wpd.nwindow = nwindowGetDefault();
				err = rendering_context->window_create(DisplayServerEnums::MAIN_WINDOW_ID, &wpd);
			}
		}
#endif
#ifdef VULKAN_ENABLED
		if (rendering_driver == "vulkan") {
			// Its shader cache, apart from the one of the (older) Mesa behind OpenGL.
			DirAccess::make_dir_recursive_absolute("sdmc:/switch/godot4/nvk_cache");
			setenv("MESA_SHADER_CACHE_DIR", "sdmc:/switch/godot4/nvk_cache", 1);
			// Freed memory the driver keeps for reuse; its default is 128. (--switch-env= wins.)
			setenv("NOUVEAU_HORIZON_BO_CACHE_MB", "32", 0);
			rendering_context = memnew(RenderingContextDriverVulkanSwitch);
			err = rendering_context->initialize();
			if (err == OK) {
				RenderingContextDriverVulkanSwitch::WindowPlatformData wpd;
				wpd.window = nwindowGetDefault();
				err = rendering_context->window_create(DisplayServerEnums::MAIN_WINDOW_ID, &wpd);
			}
		}
#endif
		if (err == OK) {
			rendering_context->window_set_size(DisplayServerEnums::MAIN_WINDOW_ID, window_size.width, window_size.height);
			rendering_context->window_set_vsync_mode(DisplayServerEnums::MAIN_WINDOW_ID, p_vsync_mode);

			rendering_device = memnew(RenderingDevice);
			err = rendering_device->initialize(rendering_context, DisplayServerEnums::MAIN_WINDOW_ID);
		}
		if (err != OK) {
			ERR_PRINT(vformat("Switch: couldn't start the '%s' renderer (%s).", rendering_driver, rendering_context ? "see above" : "not in this build"));
			if (rendering_device) {
				memdelete(rendering_device);
				rendering_device = nullptr;
			}
			if (rendering_context) {
				memdelete(rendering_context);
				rendering_context = nullptr;
			}
			return; // r_error stays ERR_UNAVAILABLE.
		}
		rendering_device->screen_create(DisplayServerEnums::MAIN_WINDOW_ID);

		RendererCompositorRD::make_current();

		hidInitializeTouchScreen();
		joypad = memnew(JoypadSwitch);
		Input::get_singleton()->set_event_dispatch_function(_dispatch_input_events);

		r_error = OK;
		return;
	}
#endif

#ifdef GLES3_ENABLED
	// Anything else falls back to OpenGL, like Android does on devices without Vulkan.
	if (rendering_driver != "opengl3") {
		WARN_PRINT(vformat("Switch does not support the '%s' rendering driver, switching to OpenGL 3 (gl_compatibility).", rendering_driver));
		rendering_driver = "opengl3";
		OS::get_singleton()->set_current_rendering_driver_name("opengl3", OS::RENDERING_SOURCE_FALLBACK);
		OS::get_singleton()->set_current_rendering_method("gl_compatibility", OS::RENDERING_SOURCE_FALLBACK);
	}

	if (rendering_driver == "opengl3") {
		gl_manager = memnew(GLManagerSwitch);
		if (gl_manager->initialize() != OK) {
			memdelete(gl_manager);
			gl_manager = nullptr;
			ERR_PRINT("Switch: failed to initialize the GLES3 context.");
			return;
		}
		RasterizerGLES3::make_current(false);
		window_set_vsync_mode(p_vsync_mode, DisplayServerEnums::MAIN_WINDOW_ID);
	}
#endif

#ifdef GLES3_ENABLED
	if (!gl_manager) {
		ERR_PRINT(vformat("Switch: no GL context for rendering driver '%s'; only 'opengl3' is supported.", rendering_driver));
		return; // r_error stays ERR_UNAVAILABLE.
	}
#endif

	hidInitializeTouchScreen();
	joypad = memnew(JoypadSwitch);

	Input::get_singleton()->set_event_dispatch_function(_dispatch_input_events);

	r_error = OK;
}

DisplayServerSwitch::~DisplayServerSwitch() {
	if (joypad) {
		memdelete(joypad);
		joypad = nullptr;
	}
#ifdef GLES3_ENABLED
	if (gl_manager) {
		memdelete(gl_manager);
		gl_manager = nullptr;
	}
#endif
#ifdef RD_ENABLED
	if (rendering_device) {
		rendering_device->screen_free(DisplayServerEnums::MAIN_WINDOW_ID);
		memdelete(rendering_device);
		rendering_device = nullptr;
	}
	if (rendering_context) {
		rendering_context->window_destroy(DisplayServerEnums::MAIN_WINDOW_ID);
		memdelete(rendering_context);
		rendering_context = nullptr;
	}
#endif
	if (native_menu) {
		memdelete(native_menu);
		native_menu = nullptr;
	}
}

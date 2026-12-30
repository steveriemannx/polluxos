/* SPDX-License-Identifier: MIT
 * Derived from wlroots tinywl (MIT). wlroots / Wayland are MIT-licensed.
 */
#define _POSIX_C_SOURCE 200809L

#include <assert.h>
#include <execinfo.h>
#include <getopt.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <signal.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <libdrm/drm_fourcc.h>
#include <libinput.h>
#include <wayland-server-core.h>
#include <wlr/backend.h>
#include <wlr/backend/drm.h>
#include <wlr/backend/libinput.h>
#include <wlr/interfaces/wlr_buffer.h>
#include <wlr/render/allocator.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/types/wlr_touch.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_data_device.h>
#include <wlr/types/wlr_idle_inhibit_v1.h>
#include <wlr/types/wlr_idle_notify_v1.h>
#include <wlr/types/wlr_input_device.h>
#include <wlr/types/wlr_keyboard.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_output_layout.h>
#include <wlr/types/wlr_pointer.h>
#include <wlr/types/wlr_primary_selection.h>
#include <wlr/types/wlr_primary_selection_v1.h>
#include <wlr/types/wlr_scene.h>
#include <wlr/types/wlr_screencopy_v1.h>
#include <wlr/types/wlr_seat.h>
#include <wlr/types/wlr_shm.h>
#include <wlr/types/wlr_subcompositor.h>
#include <wlr/types/wlr_text_input_v3.h>
#include <wlr/types/wlr_virtual_keyboard_v1.h>
#include <wlr/types/wlr_virtual_pointer_v1.h>
#include <wlr/types/wlr_viewporter.h>
#include <wlr/types/wlr_xcursor_manager.h>
#include <wlr/types/wlr_xdg_decoration_v1.h>
#include <wlr/types/wlr_xdg_output_v1.h>
#include <wlr/types/wlr_xdg_shell.h>
#include <wlr/util/log.h>
#include <wlr/xwayland.h>
#include <xkbcommon/xkbcommon.h>

#include "PolluxPowerC.h"

/* For brevity's sake, struct members are annotated where they are used. */
/* The native macOS title bar is 32pt tall with 14pt traffic lights at x = 16 /
 * 39 / 62 (centers 15.75 / 38.5 / 61.5, 8.75pt inset, 22.75pt spacing), but this
 * desktop is a 1x (non-HiDPI) 1080p screen: at the same pixel numbers it looks
 * noticeably smaller than macOS. Draw the same design scaled by the title bar
 * height ratio (38 / 32 = 1.1875) - 38px bar, 17px lights at 10 + i*27 - which
 * keeps its screen proportion. dui's self-drawn caption bar uses exactly the
 * same numbers (TrafficLights::Style::kPolluxOS), so both title bar kinds line
 * up. */
#define POLLUXDESK_TITLEBAR_HEIGHT 38
#define POLLUXDESK_TITLE_TEXT_HEIGHT 16
#define POLLUXDESK_TITLE_TEXT_SIDE_PADDING 22
#define POLLUXDESK_TITLE_TEXT_LEFT_RESERVED 100
#define POLLUXDESK_BUTTON_SIZE 17
/* Circle left edge and center-to-center distance (see the metrics comment). */
#define POLLUXDESK_TITLEBAR_INSET 10
#define POLLUXDESK_BUTTON_SPACING 27
#define POLLUXDESK_WINDOW_RADIUS 14     /* rounded window corner radius */
/* How long a session keeps painting under the login page before the swap: it
 * covers the shell's own startup (its windows paint their finished content in
 * the first frame under the transition pump; the settle is what catches the
 * startup bit that follows) without holding an already-settled desktop under
 * the login page -- the 1.0s this used to be was most of the pause after
 * pressing Return. */
#define POLLUXDESK_SESSION_SETTLE_SECONDS 0.15
/* How long the login page paints out of view before it is swapped in on logout.
 * The launcher's first buffer is already its finished page, but the extra moment
 * lets it finish anything it does right after mapping (the clock label, focus
 * styling), so the swap shows a settled page rather than one that changes just
 * after it appears. */
#define POLLUXDESK_LOGIN_SETTLE_SECONDS 0.35
#define POLLUXDESK_MENU_WIDTH 224
#define POLLUXDESK_MENU_ITEM_HEIGHT 30
#define POLLUXDESK_MENU_PADDING 6
#define POLLUXDESK_MENU_ITEMS 6
#define POLLUXDESK_MENU_SHADOW 8
#define POLLUXDESK_BACKGROUND_STRIPES 128
#define POLLUXDESK_SHADOW_BLUR 32
#define POLLUXDESK_SHADOW_MAX_ALPHA 96   /* 96/255 at the window edge */
#define POLLUXDESK_SHADOW_INACTIVE_ALPHA 42
#define POLLUXDESK_SHADOW_CORNER 14      /* rounded shadow corners */
#define POLLUXDESK_DOCK_WORKAREA_HEIGHT 100
#define POLLUXDESK_MAXIMIZE_DOCK_GAP 2
#define POLLUXDESK_SHELL_BAR_HIT_HEIGHT 40
#define POLLUXDESK_MENU_BAR_HEIGHT 36
#define POLLUXDESK_FULLSCREEN_REVEAL_HEIGHT 4
#define POLLUXDESK_FULLSCREEN_HIDE_HEIGHT 64
#define POLLUXDESK_MAXIMIZE_PREVIEW_BORDER 2
#define POLLUXDESK_MAXIMIZE_PREVIEW_SHADOW 4
#define POLLUXDESK_DRAG_SLOW_SPEED 900.0
#define POLLUXDESK_MAXIMIZED_DRAG_RESTORE_THRESHOLD 4.0
#define POLLUXDESK_DRAG_BREAKAWAY_MM 10.0
#define POLLUXDESK_DRAG_BREAKAWAY_FALLBACK_PX 38.0
#define POLLUXDESK_EDGE_TOKEN_SCREEN_LEFT UINT64_C(1)
#define POLLUXDESK_EDGE_TOKEN_SCREEN_RIGHT UINT64_C(2)
#define POLLUXDESK_EDGE_TOKEN_SCREEN_TOP UINT64_C(3)
#define POLLUXDESK_EDGE_TOKEN_MENU_BAR UINT64_C(4)
#define POLLUXDESK_EDGE_TOKEN_DOCK UINT64_C(5)
#define POLLUXDESK_EDGE_TOKEN_SCREEN_BOTTOM UINT64_C(6)
/* Edge/corner drag hotspot, measured either side of the window edge. The
 * band reaches only a few pixels into the window: whatever a client draws
 * flush against its own edge -- a scrollbar above all -- lives there, and a
 * deeper inward band put it under the compositor instead of under the app,
 * so the pointer showed a resize cursor and the bar could not be clicked.
 * The outward reach is kept small too, so the pointer does not turn into a
 * resize arrow while it is still a noticeable distance from the border. */
#define POLLUXDESK_RESIZE_BORDER_IN 3    /* how far inside the edge it grabs */
#define POLLUXDESK_RESIZE_BORDER_OUT 3   /* and how far outside */

enum polluxdesk_cursor_mode {
	POLLUXDESK_CURSOR_PASSTHROUGH,
	POLLUXDESK_CURSOR_MOVE,
	POLLUXDESK_CURSOR_RESIZE,
};

/* Input method limits.  The dictionary offers a deep list (paging through it
 * with + and - is how a Chinese IME behaves); the strip shows one page of nine
 * at a time.  Defined here because the server struct below holds both. */
#define IME_MAX_CANDIDATES 9
#define IME_MAX_ALL 90
#define IME_CANDIDATE_BYTES 64

struct polluxdesk_text_input;

struct polluxdesk_server {
	struct wl_display *wl_display;
	struct wlr_backend *backend;
	struct wlr_renderer *renderer;
	struct wlr_allocator *allocator;
	struct wlr_scene *scene;
	struct wlr_scene_output_layout *scene_layout;
	struct wlr_scene_buffer *maximize_preview;
	int maximize_preview_width;
	int maximize_preview_height;

	/* Compositor-drawn title-bar menu (right-click on a window title bar).
	 * The tree lives at the top of the scene graph and is enabled only while
	 * the menu is open. */
	struct wlr_scene_tree *window_menu_tree;
	struct wlr_scene_buffer *window_menu_panel;
	struct wlr_scene_rect *window_menu_highlight;
	struct wlr_scene_rect *window_menu_separator;
	struct wlr_scene_buffer *window_menu_labels[POLLUXDESK_MENU_ITEMS];
	struct polluxdesk_toplevel *window_menu_owner;
	bool window_menu_open;
	int window_menu_x;
	int window_menu_y;
	int window_menu_hover;

	struct wlr_xdg_shell *xdg_shell;
	struct wlr_xdg_decoration_manager_v1 *xdg_decoration_manager;
	struct wlr_screencopy_manager_v1 *screencopy_manager;
	struct wlr_xdg_output_manager_v1 *xdg_output_manager;
	struct wl_listener new_xdg_toplevel;
	struct wl_listener new_xdg_popup;
	struct wl_listener new_xdg_decoration;
	struct wl_list toplevels;
	/* XWayland window views (for the compositor-drawn titlebar/hit tests). */
	struct wl_list xwayland_views;
	struct polluxdesk_xwayland_view *xwayland_dragging;
	double xwayland_drag_dx;
	double xwayland_drag_dy;

	/* XWayland: the X11 windows (Tk, xterm, older toolkits).  wlroots
	 * provides the XWM; the compositor owns the scene nodes. */
	struct wlr_compositor *compositor;
	struct wlr_xwayland *xwayland;
	struct wl_listener new_xwayland_surface;
	struct wl_listener xwayland_ready;

	struct wlr_cursor *cursor;
	struct wlr_xcursor_manager *cursor_mgr;
	struct wlr_buffer *resize_cursor_h;      /* horizontal  <->  */
	struct wlr_buffer *resize_cursor_v;      /* vertical    ^  v */
	struct wlr_buffer *resize_cursor_nwse;   /* diagonal    \  / */
	struct wlr_buffer *resize_cursor_nesw;   /* diagonal    /  \ */
	struct wl_listener cursor_motion;
	struct wl_listener cursor_motion_absolute;
	struct wl_listener cursor_button;
	struct wl_listener cursor_axis;
	struct wl_listener cursor_frame;
	struct wl_listener cursor_touch_down;
	struct wl_listener cursor_touch_motion;
	struct wl_listener cursor_touch_up;
	struct wl_listener cursor_touch_frame;
	bool has_touch_device;
	struct polluxdesk_toplevel *hovered_titlebar_toplevel;
	int hovered_titlebar_button;
	/* Whether the login screen is the surface currently on screen. The login
	 * surface is transparent (the compositor paints the wallpaper), so the
	 * moment it becomes visible has to hide whatever the previous session still
	 * has mapped, or those windows show through the login page. */
	bool login_shell_visible;
	/* The login screen decides when to appear from wall-clock time (a client
	 * that only ever commits one frame still has to be shown), but commits used
	 * to be the only event that re-ran that check. A client that idled left the
	 * login hidden on the bare wallpaper forever. This timer re-runs the login
	 * check while it is pending and is stopped once the login is on screen. */
	struct wl_event_source *login_transition_timer;
	/* Login <-> session transition pump. The swap cannot be faded through
	 * without changing the screen's brightness, and a hard cut between two
	 * unfinished surfaces is the flash this replaces: dui paints a window's real
	 * content in the frames after it maps. So the incoming side is kept out of
	 * view while it paints and this compositor pumps its frame callbacks itself
	 * (wlroots culls occluded surfaces and would otherwise never give them a
	 * frame). The side already on screen does not change at all; when the new
	 * side has painted its real page it is swapped in within one commit -- a
	 * pure hard cut at constant brightness.
	 *
	 * Login -> session: the session windows are disabled, i.e. out of the
	 * picture, while they paint; the login page is transparent and shows the
	 * compositor wallpaper, so it looks exactly unchanged in the meantime.
	 * Logout: the login page paints behind the wallpaper while the desktop stays
	 * on screen. */
	struct wl_event_source *transition_timer;
	bool transition_pump_active;
	bool session_covered;          /* session windows out of the picture */
	bool transition_started;       /* login -> session cover already set up */
	struct timespec session_started_at;  /* when that session began painting */

	struct wlr_seat *seat;
	struct wlr_virtual_pointer_manager_v1 *virtual_pointer_mgr;
	struct wlr_virtual_keyboard_manager_v1 *virtual_keyboard_mgr;
	struct wl_listener new_input;
	struct wl_listener new_virtual_pointer;
	struct wl_listener new_virtual_keyboard;
	struct wl_listener request_cursor;
	struct wl_listener pointer_focus_change;
	struct wl_listener request_set_selection;
	struct wl_listener request_set_primary_selection;
	struct wl_list keyboards;
	enum polluxdesk_cursor_mode cursor_mode;
	struct polluxdesk_toplevel *grabbed_toplevel;
	double grab_x, grab_y;
	double drag_last_x, drag_last_y;
	struct timespec drag_last_time;
	double drag_pending_x, drag_pending_y;
	uint64_t drag_pending_token_x, drag_pending_token_y;
	uint64_t drag_released_token_x, drag_released_token_y;
	int drag_released_sign_x, drag_released_sign_y;
	bool maximize_preview_active;
	bool maximize_restore_pending;
	double maximize_restore_start_x, maximize_restore_start_y;
	struct wlr_box grab_geobox;
	uint32_t resize_edges;

	struct wlr_output_layout *output_layout;
	struct wl_list outputs;
	struct wl_listener new_output;

	/* Bumped by every write_window_state(); lets the shell tell a live
	 * window list from one left behind by an exited compositor. */
	unsigned int state_generation;
	bool cursor_warped;
	bool fullscreen_chrome_visible;
	/* True while the pointer is wearing one of the compositor's own resize
	 * cursors. Moving off a border does not change pointer focus when it stays
	 * over the same surface, and focus is the only other place the cursor is
	 * reset -- so without this the resize arrow stayed up across the whole
	 * window. */
	bool resize_cursor_shown;

	/* Input method: zwp_text_input_v3 plus the pinyin engine that used to
	 * live only inside dui's text controls.  See the "Input method" section
	 * below for why it has to sit in the compositor to reach Chromium, GTK
	 * and Qt windows. */
	struct wlr_text_input_manager_v3 *text_input_manager;
	struct wl_listener new_text_input;
	struct wl_list text_inputs;
	struct polluxdesk_text_input *ime_target;
	char ime_buffer[64];
	size_t ime_buffer_len;
	/* ime_all is what the dictionary returned; ime_candidates is the page of
	 * it the strip is showing, which is what the digit row chooses from. */
	char ime_all[IME_MAX_ALL][IME_CANDIDATE_BYTES];
	int ime_total;
	int ime_page;
	char ime_candidates[IME_MAX_CANDIDATES][IME_CANDIDATE_BYTES];
	int ime_candidate_count;
	int ime_selected;
	struct wlr_scene_tree *ime_tree;
	struct wlr_scene_buffer *ime_panel;
	struct wlr_scene_buffer *ime_labels[IME_MAX_CANDIDATES];
	struct wlr_scene_buffer *ime_page_label;

	/* Power management.  The compositor is the only component that sees every
	 * input event, so it owns idle detection.  It blanks the outputs after the
	 * configured display timeout and asks pollux-powerd to suspend after the
	 * longer system-sleep timeout.  Thresholds are read from settings.conf in
	 * minutes; 0 means "never". */
	struct wlr_idle_notifier_v1 *idle_notifier;
	struct wlr_idle_inhibit_manager_v1 *idle_inhibit;
	struct wl_listener new_idle_inhibitor;
	int idle_inhibitors;
	struct wl_event_source *power_timer;
	double last_activity;       /* monotonic seconds */
	double sleep_requested_at;  /* when the suspend request was sent */
	double sleep_retry_at;      /* cooldown after a failed request */
	bool sleep_requested;
	bool display_off;
	int display_sleep_battery_min;
	int display_sleep_ac_min;
	int sleep_battery_min;
	int sleep_ac_min;
	bool low_power_mode;
	time_t power_settings_mtime;

	/* Circular dimming spot for a stuck bright pixel.  It is a root-level
	 * scene buffer rather than a client window: it must cover every app and
	 * the wallpaper, and it must never steal input from them. */
	struct wlr_scene_tree *spot_fix_tree;
	struct wlr_scene_buffer *spot_fix_buffer;
	bool spot_fix_enabled;
	int spot_fix_x;
	int spot_fix_y;
	int spot_fix_diameter;
	int spot_fix_brightness;
	int spot_fix_applied_diameter;
	int spot_fix_applied_brightness;
};

struct polluxdesk_output {
	struct wl_list link;
	struct polluxdesk_server *server;
	struct wlr_output *wlr_output;
	struct wlr_scene_tree *background_tree;
	struct wlr_scene_rect *background_stripes[POLLUXDESK_BACKGROUND_STRIPES];
	int background_width;
	int background_height;
	struct wl_listener frame;
	struct wl_listener request_state;
	struct wl_listener destroy;
};

/* One idle-inhibitor surface (a video player, a presentation, ...).  The
 * inhibitor object itself belongs to wlroots; this only counts it so the last
 * destroy can restart the idle clock. */
struct polluxdesk_idle_inhibitor {
	struct wl_listener destroy;
	struct polluxdesk_server *server;
};

static double power_now_seconds(void) {
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return (double)now.tv_sec + (double)now.tv_nsec / 1000000000.0;
}

/* Turn every output on or off.  wlroots exposes this as an output state, so a
 * disabled output stops scanning out but keeps its mode and connector, which
 * is what makes re-enabling it on the next key press cheap. */
static void power_set_display(struct polluxdesk_server *server, bool on) {
	if (server->display_off == !on) {
		return;
	}
	struct polluxdesk_output *output;
	wl_list_for_each(output, &server->outputs, link) {
		struct wlr_output_state state;
		wlr_output_state_init(&state);
		wlr_output_state_set_enabled(&state, on);
		if (!wlr_output_commit_state(output->wlr_output, &state)) {
			wlr_log(WLR_ERROR, "power: failed to %s display %s",
				on ? "enable" : "disable",
				output->wlr_output->name);
		}
		wlr_output_state_finish(&state);
		if (on) {
			wlr_output_schedule_frame(output->wlr_output);
		}
	}
	server->display_off = !on;
	wlr_log(WLR_INFO, "power: display %s", on ? "on" : "off");
}

/* Any real input resets idleness and wakes the display immediately.  This is
 * called before the event is forwarded, so a key that arrives while the panel
 * is dark is not lost to a client. */
static void power_note_activity(struct polluxdesk_server *server) {
	server->last_activity = power_now_seconds();
	server->sleep_requested = false;
	if (server->idle_notifier != NULL && server->seat != NULL) {
		wlr_idle_notifier_v1_notify_activity(server->idle_notifier,
			server->seat);
	}
	if (server->display_off) {
		power_set_display(server, true);
	}
}

static void idle_inhibitor_destroy(struct wl_listener *listener, void *data) {
	(void)data;
	struct polluxdesk_idle_inhibitor *entry =
		wl_container_of(listener, entry, destroy);
	struct polluxdesk_server *server = entry->server;
	wl_list_remove(&entry->destroy.link);
	free(entry);
	if (server->idle_inhibitors > 0) {
		server->idle_inhibitors--;
	}
	if (server->idle_notifier != NULL) {
		wlr_idle_notifier_v1_set_inhibited(server->idle_notifier,
			server->idle_inhibitors > 0);
	}
	if (server->idle_inhibitors == 0) {
		// Idleness starts again when the last inhibitor goes away, rather
		// than counting the whole film as idle time.
		server->last_activity = power_now_seconds();
		if (server->display_off) {
			power_set_display(server, true);
		}
	}
}

static void idle_inhibitor_new(struct wl_listener *listener, void *data) {
	struct polluxdesk_server *server =
		wl_container_of(listener, server, new_idle_inhibitor);
	struct wlr_idle_inhibitor_v1 *inhibitor = data;
	struct polluxdesk_idle_inhibitor *entry = calloc(1, sizeof(*entry));
	if (entry == NULL) {
		return;
	}
	entry->server = server;
	entry->destroy.notify = idle_inhibitor_destroy;
	wl_signal_add(&inhibitor->events.destroy, &entry->destroy);
	server->idle_inhibitors++;
	if (server->idle_notifier != NULL) {
		wlr_idle_notifier_v1_set_inhibited(server->idle_notifier, true);
	}
	server->last_activity = power_now_seconds();
	if (server->display_off) {
		power_set_display(server, true);
	}
}

enum polluxdesk_titlebar_button {
	POLLUXDESK_BUTTON_CLOSE,
	POLLUXDESK_BUTTON_MINIMIZE,
	POLLUXDESK_BUTTON_FULLSCREEN,
};

/* A one-shot, malloc-backed ARGB8888 wlr_buffer used for the soft window
 * shadows. wlroots renderers can consume DATA_PTR buffers through
 * wlr_buffer_begin_data_ptr_access(), so no GPU upload path is needed. */
struct polluxdesk_shadow_buffer {
	struct wlr_buffer base;
	uint32_t *pixels;
};

struct polluxdesk_toplevel {
	struct wl_list link;
	struct polluxdesk_server *server;
	struct wlr_xdg_toplevel *xdg_toplevel;
	struct wlr_scene_tree *scene_tree;
	struct wlr_scene_tree *content_tree;
	struct wlr_scene_rect *content_background;
	struct wlr_scene_rect *titlebar;
	/* 1px separator between the title bar and the client content. */
	struct wlr_scene_rect *titlebar_line;
	struct wlr_scene_buffer *dock_glass;
	int dock_glass_width;
	int dock_glass_height;
	int dock_glass_radius;
	struct wlr_scene_buffer *title_text;
	struct wlr_scene_buffer *titlebar_buttons[3];
	struct wlr_buffer *titlebar_button_buffers[3][2];
	struct wlr_scene_buffer *titlebar_button_glyphs[3];
	int titlebar_button_color_state;
	struct wlr_scene_buffer *corners[4];   /* rounded-corner wallpaper masks */
	int corner_abs_y;                      /* gradient key of the corner masks */
	int corner_shadow_alpha;
	struct wlr_scene_buffer *shadow;
	int shadow_width;
	int shadow_height;
	int shadow_alpha;
	char *title_text_value;
	int title_text_width;
	int title_text_height;
	int title_text_max_width;
	bool title_text_active;
	bool title_text_valid;
	bool is_desktop;
	bool is_dock;
	bool is_login_shell;
	struct wlr_box dock_hit_box;
	int dock_hit_radius;
	bool dock_hit_box_valid;
	bool is_menu_bar;
	bool is_borderless;
	bool is_overlay;
	bool overlay_positioned;
	bool client_side_decorated;
	bool alpha_debugged;
	/* Commits that carried a buffer. dui's first frame after a window maps is
	 * its bare window background (flat dark #2D2D30) before the controls are
	 * laid out - showing a shell window at that point is the dark flash when
	 * logging in or out. */
	int frames_painted;
	/* When the first buffer arrived. The transition rules fall back to this
	 * after a grace period, so a client that paints once and then idles can
	 * never hold the compositor on the bare wallpaper. */
	struct timespec first_buffer_at;
	bool has_first_buffer;
	bool minimized;
	bool activated;
	/* Set between a minimize and the shell reporting that it has grabbed
	 * the window's pixels; the window stays on screen for that long. */
	bool pending_thumb;
	struct timespec thumb_since;
	struct wlr_xdg_toplevel_decoration_v1 *decoration;
	struct wl_listener decoration_request_mode;
	struct wl_listener decoration_destroy;
	bool maximized;
	bool restore_geometry_pending;
	bool fullscreen;
	bool fullscreen_restore_maximized;
	struct wlr_box fullscreen_restore_geo;
	bool menu_open;      /* desktop shell dropdown is visible */
	struct wlr_box restore_geo;
	struct wl_listener map;
	struct wl_listener unmap;
	struct wl_listener commit;
	struct wl_listener set_title;
	struct wl_listener destroy;
	struct wl_listener request_move;
	struct wl_listener request_resize;
	struct wl_listener request_maximize;
	struct wl_listener request_fullscreen;
};

struct polluxdesk_popup {
	struct wlr_xdg_popup *xdg_popup;
	struct wl_listener commit;
	struct wl_listener set_title;
	struct wl_listener destroy;
};

struct polluxdesk_keyboard {
	struct wl_list link;
	struct polluxdesk_server *server;
	struct wlr_keyboard *wlr_keyboard;

	struct wl_listener modifiers;
	struct wl_listener key;
	struct wl_listener destroy;
};

/* One zwp_text_input_v3 created by a client (a focused text field). */
struct polluxdesk_text_input {
	struct wl_list link;
	struct polluxdesk_server *server;
	struct wlr_text_input_v3 *wlr;

	struct wl_listener enable;
	struct wl_listener commit;
	struct wl_listener disable;
	struct wl_listener destroy;
};


#ifndef BTN_LEFT
#define BTN_LEFT 0x110
#endif
#ifndef BTN_RIGHT
#define BTN_RIGHT 0x111
#endif

/* macOS traffic-light colors (red / yellow / green). */
static const float kButtonColors[3][4] = {
	/* macOS #FF5F57 / #FEBC2E / #28C840 */
	{ 0xFF / 255.0f, 0x5F / 255.0f, 0x57 / 255.0f, 1.0f },
	{ 254.0f / 255.0f, 188.0f / 255.0f, 46.0f / 255.0f, 1.0f },
	{ 40.0f / 255.0f, 200.0f / 255.0f, 64.0f / 255.0f, 1.0f },
};
static const float kInactiveButtonColor[4] = {
	/* macOS #C9C9C9 */
	201.0f / 255.0f, 201.0f / 255.0f, 201.0f / 255.0f, 1.0f,
};

/* Frosted titlebar / light Big Sur gradient. */
static const float kTitlebarColor[4]    = { 0.93f, 0.94f, 0.96f, 0.94f };
static const float kTitlebarLineColor[4]= { 0.00f, 0.00f, 0.00f, 0.14f };
static float gBackgroundTop[4]           = { 0.44f, 0.66f, 0.97f, 1.0f };
static float gBackgroundBottom[4]        = { 0.91f, 0.93f, 0.98f, 1.0f };
static volatile sig_atomic_t g_settings_reload = 0;

static void settings_signal_handler(int signal_number) {
	(void)signal_number;
	g_settings_reload = 1;
}

static void shadow_buffer_destroy(struct wlr_buffer *wlr_buffer) {
	struct polluxdesk_shadow_buffer *shadow =
		wl_container_of(wlr_buffer, shadow, base);
	free(shadow->pixels);
	free(shadow);
}

static bool shadow_buffer_begin_data_ptr_access(struct wlr_buffer *wlr_buffer,
		uint32_t flags, void **data, uint32_t *format, size_t *stride) {
	(void)flags;
	struct polluxdesk_shadow_buffer *shadow =
		wl_container_of(wlr_buffer, shadow, base);
	*data = shadow->pixels;
	*format = DRM_FORMAT_ARGB8888;
	*stride = (size_t)wlr_buffer->width * 4;
	return true;
}

static void shadow_buffer_end_data_ptr_access(struct wlr_buffer *wlr_buffer) {
	(void)wlr_buffer;
}

static const struct wlr_buffer_impl shadow_buffer_impl = {
	.destroy = shadow_buffer_destroy,
	.begin_data_ptr_access = shadow_buffer_begin_data_ptr_access,
	.end_data_ptr_access = shadow_buffer_end_data_ptr_access,
};

static FT_Library g_title_font_library;
static bool g_title_font_library_ready;

static uint32_t utf8_next_codepoint(const unsigned char **cursor) {
	const unsigned char *p = *cursor;
	if (*p < 0x80) {
		*cursor = p + 1;
		return *p;
	}
	if ((*p & 0xE0) == 0xC0 && (p[1] & 0xC0) == 0x80) {
		*cursor = p + 2;
		return ((uint32_t)(p[0] & 0x1F) << 6) | (uint32_t)(p[1] & 0x3F);
	}
	if ((*p & 0xF0) == 0xE0 && (p[1] & 0xC0) == 0x80 &&
			(p[2] & 0xC0) == 0x80) {
		*cursor = p + 3;
		return ((uint32_t)(p[0] & 0x0F) << 12) |
			((uint32_t)(p[1] & 0x3F) << 6) | (uint32_t)(p[2] & 0x3F);
	}
	if ((*p & 0xF8) == 0xF0 && (p[1] & 0xC0) == 0x80 &&
			(p[2] & 0xC0) == 0x80 && (p[3] & 0xC0) == 0x80) {
		*cursor = p + 4;
		return ((uint32_t)(p[0] & 0x07) << 18) |
			((uint32_t)(p[1] & 0x3F) << 12) |
			((uint32_t)(p[2] & 0x3F) << 6) | (uint32_t)(p[3] & 0x3F);
	}
	*cursor = p + 1;
	return 0xFFFD;
}

static struct wlr_buffer *text_buffer_create(const char *text,
		uint8_t red, uint8_t green, uint8_t blue, int font_px,
		int max_width) {
	if (text == NULL || text[0] == '\0' || max_width <= 0 ||
			!FcInit() || (!g_title_font_library_ready &&
			FT_Init_FreeType(&g_title_font_library) != 0)) {
		return NULL;
	}
	g_title_font_library_ready = true;

	size_t text_bytes = strlen(text);
	uint32_t *codepoints = calloc(text_bytes + 1, sizeof(*codepoints));
	if (codepoints == NULL) {
		return NULL;
	}
	FcCharSet *charset = FcCharSetCreate();
	if (charset == NULL) {
		free(codepoints);
		return NULL;
	}
	size_t count = 0;
	const unsigned char *cursor = (const unsigned char *)text;
	while (*cursor != '\0' && count < text_bytes) {
		uint32_t cp = utf8_next_codepoint(&cursor);
		codepoints[count++] = cp;
		FcCharSetAddChar(charset, (FcChar32)cp);
	}

	FcPattern *pattern = FcPatternCreate();
	if (pattern == NULL) {
		FcCharSetDestroy(charset);
		free(codepoints);
		return NULL;
	}
	FcPatternAddString(pattern, FC_FAMILY, (const FcChar8 *)"sans-serif");
	FcPatternAddCharSet(pattern, FC_CHARSET, charset);
	FcConfigSubstitute(NULL, pattern, FcMatchPattern);
	FcDefaultSubstitute(pattern);
	FcResult result;
	FcPattern *match = FcFontMatch(NULL, pattern, &result);
	FcPatternDestroy(pattern);
	FcCharSetDestroy(charset);
	if (match == NULL) {
		free(codepoints);
		return NULL;
	}
	FcChar8 *font_path = NULL;
	if (FcPatternGetString(match, FC_FILE, 0, &font_path) != FcResultMatch) {
		FcPatternDestroy(match);
		free(codepoints);
		return NULL;
	}
	FT_Face face;
	FT_Error error = FT_New_Face(g_title_font_library,
		(const char *)font_path, 0, &face);
	FcPatternDestroy(match);
	if (error != 0 || FT_Set_Pixel_Sizes(face, 0, (FT_UInt)font_px) != 0) {
		if (error == 0) {
			FT_Done_Face(face);
		}
		free(codepoints);
		return NULL;
	}

	FT_UInt previous = 0;
	FT_Pos advance = 0;
	for (size_t i = 0; i < count; ++i) {
		FT_UInt glyph = FT_Get_Char_Index(face, codepoints[i]);
		if (glyph == 0 || FT_Load_Glyph(face, glyph, FT_LOAD_DEFAULT) != 0) {
			previous = 0;
			continue;
		}
		if (previous != 0 && FT_HAS_KERNING(face)) {
			FT_Vector kerning;
			if (FT_Get_Kerning(face, previous, glyph, FT_KERNING_DEFAULT,
					&kerning) == 0) {
				advance += kerning.x;
			}
		}
		advance += face->glyph->advance.x;
		previous = glyph;
	}
	int text_width = (int)((advance + 63) >> 6);
	if (text_width > max_width) {
		text_width = max_width;
	}
	if (text_width < 1) {
		FT_Done_Face(face);
		free(codepoints);
		return NULL;
	}
	/* The bitmap is as tall as the font needs: a fixed 18px box clipped the
	 * descenders (and the bottom strokes of tall CJK glyphs) once the
	 * candidate strip started using a larger face than the window titles. */
	const int ascent = (int)((face->size->metrics.ascender + 63) >> 6);
	const int descent = (int)(-((face->size->metrics.descender - 63) >> 6));
	const int text_height = ascent + descent + 2;
	struct polluxdesk_shadow_buffer *buffer = calloc(1, sizeof(*buffer));
	if (buffer == NULL) {
		FT_Done_Face(face);
		free(codepoints);
		return NULL;
	}
	buffer->pixels = calloc((size_t)text_width * text_height,
		sizeof(*buffer->pixels));
	if (buffer->pixels == NULL) {
		free(buffer);
		FT_Done_Face(face);
		free(codepoints);
		return NULL;
	}

	const int baseline = ascent + 1;
	FT_Pos pen_x = 0;
	previous = 0;
	for (size_t i = 0; i < count; ++i) {
		FT_UInt glyph = FT_Get_Char_Index(face, codepoints[i]);
		if (glyph == 0 || FT_Load_Glyph(face, glyph,
				FT_LOAD_RENDER | FT_LOAD_TARGET_NORMAL) != 0) {
			previous = 0;
			continue;
		}
		if (previous != 0 && FT_HAS_KERNING(face)) {
			FT_Vector kerning;
			if (FT_Get_Kerning(face, previous, glyph, FT_KERNING_DEFAULT,
					&kerning) == 0) {
				pen_x += kerning.x;
			}
		}
		FT_GlyphSlot slot = face->glyph;
		int glyph_x = (int)(pen_x >> 6) + slot->bitmap_left;
		int glyph_y = baseline - slot->bitmap_top;
		for (unsigned int y = 0; y < slot->bitmap.rows; ++y) {
			int pixel_y = glyph_y + (int)y;
			if (pixel_y < 0 || pixel_y >= text_height) {
				continue;
			}
			const unsigned char *row = slot->bitmap.buffer +
				(size_t)y * (size_t)abs(slot->bitmap.pitch);
			for (unsigned int x = 0; x < slot->bitmap.width; ++x) {
				int pixel_x = glyph_x + (int)x;
				if (pixel_x < 0 || pixel_x >= text_width) {
					continue;
				}
				uint8_t coverage = 0;
				if (slot->bitmap.pixel_mode == FT_PIXEL_MODE_GRAY) {
					coverage = row[x];
				} else if (slot->bitmap.pixel_mode == FT_PIXEL_MODE_MONO) {
					coverage = (row[x >> 3] & (0x80 >> (x & 7))) ? 255 : 0;
				}
				if (coverage == 0) {
					continue;
				}
				uint8_t r = (uint8_t)((uint16_t)red * coverage / 255);
				uint8_t g = (uint8_t)((uint16_t)green * coverage / 255);
				uint8_t b = (uint8_t)((uint16_t)blue * coverage / 255);
				buffer->pixels[pixel_y * text_width + pixel_x] =
					(uint32_t)coverage << 24 | (uint32_t)r << 16 |
					(uint32_t)g << 8 | b;
			}
		}
		pen_x += slot->advance.x;
		previous = glyph;
	}
	FT_Done_Face(face);
	free(codepoints);
	wlr_buffer_init(&buffer->base, &shadow_buffer_impl, text_width, text_height);
	return &buffer->base;
}

static struct wlr_buffer *title_text_buffer_create(const char *text,
		bool active, int max_width) {
	return text_buffer_create(text, active ? 43 : 126, active ? 47 : 131,
		active ? 54 : 141, POLLUXDESK_TITLE_TEXT_HEIGHT, max_width);
}

/* Signed distance to the rounded-rectangle window outline. Negative inside,
 * positive outside. */
static float rounded_rect_distance(float x, float y,
		float cx, float cy, float half_w, float half_h, float radius) {
	float qx = fabsf(x - cx) - (half_w - radius);
	float qy = fabsf(y - cy) - (half_h - radius);
	float outside_x = fmaxf(qx, 0.0f);
	float outside_y = fmaxf(qy, 0.0f);
	float outside = sqrtf(outside_x * outside_x + outside_y * outside_y);
	float inside = fminf(fmaxf(qx, qy), 0.0f);
	return inside + outside - radius;
}

/* Soft, compositor-owned macOS shadow. The pixels form a transparent center
 * and a quadratic alpha falloff around the outline; there are no nested
 * rectangles, so no black banding at the shadow edge. */
static struct wlr_buffer *shadow_buffer_create(int width, int height,
		int max_alpha) {
	const int blur = POLLUXDESK_SHADOW_BLUR;
	const int corner = POLLUXDESK_SHADOW_CORNER;
	const int bw = width + blur * 2;
	const int bh = height + blur * 2;
	if (width <= 0 || height <= 0) {
		return NULL;
	}

	struct polluxdesk_shadow_buffer *shadow = calloc(1, sizeof(*shadow));
	if (shadow == NULL) {
		return NULL;
	}
	shadow->pixels = calloc((size_t)bw * bh, sizeof(uint32_t));
	if (shadow->pixels == NULL) {
		free(shadow);
		return NULL;
	}

	const float cx = (float)blur + (float)width * 0.5f;
	const float cy = (float)blur + (float)height * 0.5f;
	const float half_w = (float)width * 0.5f;
	const float half_h = (float)height * 0.5f;
	const float shadow_alpha = (float)max_alpha;

	for (int y = 0; y < bh; ++y) {
		for (int x = 0; x < bw; ++x) {
			float d = rounded_rect_distance((float)x, (float)y,
				cx, cy, half_w, half_h, (float)corner);
			uint8_t a = 0;
			if (d > 0.0f && d < (float)blur) {
				float t = d / (float)blur;
				float falloff = (1.0f - t) * (1.0f - t);
				a = (uint8_t)(shadow_alpha * falloff + 0.5f);
			}
			/* Premultiplied black: ARGB = 0xAARRGGBB with A in the top
			 * byte. Keeping the center fully transparent lets the client
			 * surface and titlebar remain the only content inside. */
			shadow->pixels[y * bw + x] = (uint32_t)a << 24;
		}
	}

	wlr_buffer_init(&shadow->base, &shadow_buffer_impl, bw, bh);
	return &shadow->base;
}

/* ---------------------------------------------------------------------------
 * Title-bar menu
 *
 * A small compositor-drawn menu: right-click a window title bar and it offers
 * minimize / zoom / fullscreen / half-screen / close. It is rendered with the
 * same FreeType path as the window titles, lives in its own top-most scene
 * tree, and is modal until the next click, Escape, or a focus change.
 * -------------------------------------------------------------------------*/
static const int kMenuRowY[POLLUXDESK_MENU_ITEMS] = {
	6, 36, 66, 96, 126, 163
};
static const char *kMenuLabels[POLLUXDESK_MENU_ITEMS] = {
	"最小化", "缩放", "全屏", "左半屏", "右半屏", "关闭"
};
#define POLLUXDESK_MENU_HEIGHT (163 + POLLUXDESK_MENU_ITEM_HEIGHT + 6)

static struct wlr_buffer *rounded_panel_buffer_create(int width, int height) {
	const int margin = POLLUXDESK_MENU_SHADOW;
	const int bw = width + margin * 2;
	const int bh = height + margin * 2;
	const float radius = 10.0f;

	struct polluxdesk_shadow_buffer *panel = calloc(1, sizeof(*panel));
	if (panel == NULL) {
		return NULL;
	}
	panel->pixels = calloc((size_t)bw * bh, sizeof(uint32_t));
	if (panel->pixels == NULL) {
		free(panel);
		return NULL;
	}

	const float cx = margin + width * 0.5f;
	const float cy = margin + height * 0.5f;
	for (int y = 0; y < bh; ++y) {
		for (int x = 0; x < bw; ++x) {
			const float d = rounded_rect_distance((float)x + 0.5f,
				(float)y + 0.5f, cx, cy, width * 0.5f, height * 0.5f,
				radius);
			uint32_t pixel = 0;
			if (d <= 0.5f) {
				float coverage = 0.5f - d;
				if (coverage < 0.0f) coverage = 0.0f;
				if (coverage > 1.0f) coverage = 1.0f;
				const uint8_t alpha = (uint8_t)(250.0f * coverage + 0.5f);
				uint8_t r = 247, g = 247, b = 250;
				if (d > -1.0f) {
					r = 214; g = 214; b = 220;   /* hairline border */
				}
				pixel = (uint32_t)alpha << 24 | (uint32_t)r << 16 |
					(uint32_t)g << 8 | b;
			} else if (d < (float)margin) {
				const float t = d / (float)margin;
				const uint8_t alpha = (uint8_t)(70.0f * (1.0f - t) *
					(1.0f - t) + 0.5f);
				pixel = (uint32_t)alpha << 24;
			}
			panel->pixels[y * bw + x] = pixel;
		}
	}
	wlr_buffer_init(&panel->base, &shadow_buffer_impl, bw, bh);
	return &panel->base;
}

static struct wlr_buffer *menu_panel_buffer_create(void) {
	return rounded_panel_buffer_create(POLLUXDESK_MENU_WIDTH,
		POLLUXDESK_MENU_HEIGHT);
}

static void window_menu_ensure(struct polluxdesk_server *server) {
	if (server->window_menu_tree != NULL) {
		return;
	}
	struct wlr_scene_tree *tree = wlr_scene_tree_create(&server->scene->tree);
	if (tree == NULL) {
		return;
	}
	server->window_menu_tree = tree;
	server->window_menu_panel = wlr_scene_buffer_create(tree, NULL);
	const float highlight[4] = { 0.10f, 0.46f, 0.98f, 0.16f };
	server->window_menu_highlight = wlr_scene_rect_create(tree, 1, 1, highlight);
	const float separator[4] = { 0.0f, 0.0f, 0.0f, 0.14f };
	server->window_menu_separator = wlr_scene_rect_create(tree, 1, 1, separator);
	for (int i = 0; i < POLLUXDESK_MENU_ITEMS; ++i) {
		server->window_menu_labels[i] = wlr_scene_buffer_create(tree, NULL);
	}
	wlr_scene_node_set_enabled(&tree->node, false);
}

static void window_menu_close(struct polluxdesk_server *server) {
	if (server == NULL) {
		return;
	}
	server->window_menu_open = false;
	server->window_menu_owner = NULL;
	server->window_menu_hover = -1;
	if (server->window_menu_tree != NULL) {
		wlr_scene_node_set_enabled(&server->window_menu_tree->node, false);
	}
}

static void window_menu_update_hover(struct polluxdesk_server *server,
		double lx, double ly) {
	if (!server->window_menu_open) {
		return;
	}
	int hover = -1;
	if (lx >= server->window_menu_x &&
			lx < server->window_menu_x + POLLUXDESK_MENU_WIDTH &&
			ly >= server->window_menu_y &&
			ly < server->window_menu_y + POLLUXDESK_MENU_HEIGHT) {
		for (int i = 0; i < POLLUXDESK_MENU_ITEMS; ++i) {
			const int top = server->window_menu_y + kMenuRowY[i];
			if (ly >= top && ly < top + POLLUXDESK_MENU_ITEM_HEIGHT) {
				hover = i;
				break;
			}
		}
	}
	if (hover == server->window_menu_hover) {
		return;
	}
	server->window_menu_hover = hover;
	if (server->window_menu_highlight == NULL) {
		return;
	}
	if (hover < 0) {
		wlr_scene_node_set_enabled(
			&server->window_menu_highlight->node, false);
		return;
	}
	wlr_scene_rect_set_size(server->window_menu_highlight,
		POLLUXDESK_MENU_WIDTH - 12, POLLUXDESK_MENU_ITEM_HEIGHT - 2);
	wlr_scene_node_set_position(&server->window_menu_highlight->node,
		6, kMenuRowY[hover] + 1);
	wlr_scene_node_set_enabled(&server->window_menu_highlight->node, true);
}

static void window_menu_show(struct polluxdesk_server *server,
		struct polluxdesk_toplevel *owner, int x, int y) {
	window_menu_ensure(server);
	if (server->window_menu_tree == NULL) {
		return;
	}
	server->window_menu_owner = owner;
	server->window_menu_open = true;
	server->window_menu_x = x;
	server->window_menu_y = y;
	server->window_menu_hover = -1;

	if (server->window_menu_panel != NULL) {
		struct wlr_buffer *panel = menu_panel_buffer_create();
		if (panel != NULL) {
			wlr_scene_buffer_set_buffer(server->window_menu_panel, panel);
			wlr_scene_node_set_position(&server->window_menu_panel->node,
				-POLLUXDESK_MENU_SHADOW, -POLLUXDESK_MENU_SHADOW);
			wlr_buffer_drop(panel);
		}
	}

	for (int i = 0; i < POLLUXDESK_MENU_ITEMS; ++i) {
		struct wlr_scene_buffer *label = server->window_menu_labels[i];
		if (label == NULL) {
			continue;
		}
		struct wlr_buffer *buffer = title_text_buffer_create(kMenuLabels[i],
			true, POLLUXDESK_MENU_WIDTH - 24);
		if (buffer == NULL) {
			wlr_scene_node_set_enabled(&label->node, false);
			continue;
		}
		wlr_scene_buffer_set_buffer(label, buffer);
		wlr_buffer_drop(buffer);
		wlr_scene_node_set_position(&label->node, 14,
			kMenuRowY[i] + (POLLUXDESK_MENU_ITEM_HEIGHT - 18) / 2);
		wlr_scene_node_set_enabled(&label->node, true);
	}

	if (server->window_menu_separator != NULL) {
		wlr_scene_rect_set_size(server->window_menu_separator,
			POLLUXDESK_MENU_WIDTH - 24, 1);
		wlr_scene_node_set_position(&server->window_menu_separator->node,
			12, kMenuRowY[5] - 4);
		wlr_scene_node_set_enabled(
			&server->window_menu_separator->node, true);
	}
	if (server->window_menu_highlight != NULL) {
		wlr_scene_node_set_enabled(
			&server->window_menu_highlight->node, false);
	}

	wlr_scene_node_set_position(&server->window_menu_tree->node, x, y);
	wlr_scene_node_set_enabled(&server->window_menu_tree->node, true);
	wlr_scene_node_raise_to_top(&server->window_menu_tree->node);
	window_menu_update_hover(server, server->cursor->x, server->cursor->y);
}

/* Wallpaper gradient color at absolute output coordinate `y` (the Big Sur
 * background is a pure vertical linear gradient between two stops). */
static struct wlr_output *server_get_primary_output(struct polluxdesk_server *server);
static void server_get_output_box(struct polluxdesk_server *server, struct wlr_box *box);
static void server_session_starting(struct polluxdesk_server *server);
static void server_force_full_damage(struct polluxdesk_server *server);

static uint32_t background_color_at(struct polluxdesk_server *server, int y) {
	struct wlr_box box;
	server_get_output_box(server, &box);
	float t = box.height > 1
		? (float)(y - box.y) / (float)(box.height - 1) : 0.0f;
	if (t < 0.0f) { t = 0.0f; }
	if (t > 1.0f) { t = 1.0f; }
	uint32_t r = (uint32_t)((gBackgroundTop[0] +
		(gBackgroundBottom[0] - gBackgroundTop[0]) * t) * 255.0f + 0.5f);
	uint32_t g = (uint32_t)((gBackgroundTop[1] +
		(gBackgroundBottom[1] - gBackgroundTop[1]) * t) * 255.0f + 0.5f);
	uint32_t b = (uint32_t)((gBackgroundTop[2] +
		(gBackgroundBottom[2] - gBackgroundTop[2]) * t) * 255.0f + 0.5f);
	return 0xFF000000u | (r << 16) | (g << 8) | b;
}

/* Circular macOS traffic light: an anti-aliased filled disc of `color`
 * (RGBA 0..1) in a size x size pixmap. */
static struct wlr_buffer *circle_button_buffer_create(
		const float color[4], int size) {
	struct polluxdesk_shadow_buffer *buf = calloc(1, sizeof(*buf));
	if (buf == NULL) {
		return NULL;
	}
	buf->pixels = calloc((size_t)size * size, sizeof(uint32_t));
	if (buf->pixels == NULL) {
		free(buf);
		return NULL;
	}
	const float c = (float)size * 0.5f;
	const float radius = c - 0.5f;
	for (int y = 0; y < size; ++y) {
		for (int x = 0; x < size; ++x) {
			float dx = (float)x + 0.5f - c;
			float dy = (float)y + 0.5f - c;
			float d = sqrtf(dx * dx + dy * dy);
			float a = fminf(fmaxf(radius - d + 0.5f, 0.0f), 1.0f)
				* color[3];
			uint8_t va = (uint8_t)(a * 255.0f + 0.5f);
			/* Premultiplied ARGB8888. */
			uint8_t vr = (uint8_t)(color[0] * a * 255.0f + 0.5f);
			uint8_t vg = (uint8_t)(color[1] * a * 255.0f + 0.5f);
			uint8_t vb = (uint8_t)(color[2] * a * 255.0f + 0.5f);
			buf->pixels[y * size + x] =
				((uint32_t)va << 24) | ((uint32_t)vr << 16) |
				((uint32_t)vg << 8) | vb;
		}
	}
	wlr_buffer_init(&buf->base, &shadow_buffer_impl, size, size);
	return &buf->base;
}

/* Radial mask for the stuck-pixel dimmer: the centre is at full darkness,
 * then the alpha fades smoothly to transparent at the rim.  A solid disc
 * left a visible hard circle of its own on the white screen. */
static struct wlr_buffer *spot_fix_mask_buffer_create(int size, int darkness) {
	if (size < 1 || darkness <= 0) {
		return NULL;
	}
	struct polluxdesk_shadow_buffer *buf = calloc(1, sizeof(*buf));
	if (buf == NULL) {
		return NULL;
	}
	buf->pixels = calloc((size_t)size * size, sizeof(uint32_t));
	if (buf->pixels == NULL) {
		free(buf);
		return NULL;
	}
	const float centre = (float)size * 0.5f;
	const float max_alpha = (float)darkness / 100.0f;
	for (int y = 0; y < size; ++y) {
		for (int x = 0; x < size; ++x) {
			const float dx = (float)x + 0.5f - centre;
			const float dy = (float)y + 0.5f - centre;
			const float r = sqrtf(dx * dx + dy * dy) / centre;
			/* Linear from the centre all the way to the rim: no flat
			 * plateau.  The centre pixel has the full requested darkness
			 * and the alpha reaches zero continuously at r = 1. */
			float coverage = 1.0f - r;
			if (coverage < 0.0f) {
				coverage = 0.0f;
			}
			const uint8_t a =
				(uint8_t)(coverage * max_alpha * 255.0f + 0.5f);
			/* Premultiplied black: only the alpha byte is non-zero. */
			buf->pixels[y * size + x] = (uint32_t)a << 24;
		}
	}
	wlr_buffer_init(&buf->base, &shadow_buffer_impl, size, size);
	return &buf->base;
}

enum polluxdesk_resize_cursor {
	POLLUXDESK_RESIZE_CURSOR_H,
	POLLUXDESK_RESIZE_CURSOR_V,
	POLLUXDESK_RESIZE_CURSOR_NWSE,
	POLLUXDESK_RESIZE_CURSOR_NESW,
};

static void cursor_put_pixel(uint32_t *pixels, int size, int x, int y,
		uint32_t color) {
	if (x >= 0 && x < size && y >= 0 && y < size) {
		pixels[y * size + x] = color;
	}
}

static void cursor_draw_line(uint32_t *pixels, int size,
		int x0, int y0, int x1, int y1, int thickness, uint32_t color) {
	int dx = abs(x1 - x0);
	int dy = abs(y1 - y0);
	int sx = x0 < x1 ? 1 : -1;
	int sy = y0 < y1 ? 1 : -1;
	int err = dx - dy;
	int first_offset = -(thickness - 1) / 2;
	int last_offset = thickness / 2;
	while (true) {
		for (int oy = first_offset; oy <= last_offset; ++oy) {
			for (int ox = first_offset; ox <= last_offset; ++ox) {
				cursor_put_pixel(pixels, size, x0 + ox, y0 + oy, color);
			}
		}
		if (x0 == x1 && y0 == y1) {
			break;
		}
		int e2 = 2 * err;
		if (e2 > -dy) {
			err -= dy;
			x0 += sx;
		}
		if (e2 < dx) {
			err += dx;
			y0 += sy;
		}
	}
}

static void cursor_fill_triangle(uint32_t *pixels, int size,
		int x0, int y0, int x1, int y1, int x2, int y2, uint32_t color) {
	int min_x = x0 < x1 ? (x0 < x2 ? x0 : x2) : (x1 < x2 ? x1 : x2);
	int max_x = x0 > x1 ? (x0 > x2 ? x0 : x2) : (x1 > x2 ? x1 : x2);
	int min_y = y0 < y1 ? (y0 < y2 ? y0 : y2) : (y1 < y2 ? y1 : y2);
	int max_y = y0 > y1 ? (y0 > y2 ? y0 : y2) : (y1 > y2 ? y1 : y2);
	for (int y = min_y; y <= max_y; ++y) {
		for (int x = min_x; x <= max_x; ++x) {
			int d1 = (x - x0) * (y1 - y0) - (y - y0) * (x1 - x0);
			int d2 = (x - x1) * (y2 - y1) - (y - y1) * (x2 - x1);
			int d3 = (x - x2) * (y0 - y2) - (y - y2) * (x0 - x2);
			bool has_neg = (d1 < 0) || (d2 < 0) || (d3 < 0);
			bool has_pos = (d1 > 0) || (d2 > 0) || (d3 > 0);
			if (!(has_neg && has_pos)) {
				cursor_put_pixel(pixels, size, x, y, color);
			}
		}
	}
}

static bool cursor_point_in_triangle(double px, double py,
		double x0, double y0, double x1, double y1, double x2, double y2) {
	double d1 = (px - x0) * (y1 - y0) - (py - y0) * (x1 - x0);
	double d2 = (px - x1) * (y2 - y1) - (py - y1) * (x2 - x1);
	double d3 = (px - x2) * (y0 - y2) - (py - y2) * (x0 - x2);
	bool has_neg = d1 < 0.0 || d2 < 0.0 || d3 < 0.0;
	bool has_pos = d1 > 0.0 || d2 > 0.0 || d3 > 0.0;
	return !(has_neg && has_pos);
}

/* Four-sample coverage keeps half-pixel icon placement centered and crisp. */
static void cursor_fill_triangle_antialiased(uint32_t *pixels, int size,
		double x0, double y0, double x1, double y1,
		double x2, double y2) {
	const double sample[2] = { 0.25, 0.75 };
	for (int y = 0; y < size; ++y) {
		for (int x = 0; x < size; ++x) {
			int covered = 0;
			for (int sy = 0; sy < 2; ++sy) {
				for (int sx = 0; sx < 2; ++sx) {
					covered += cursor_point_in_triangle(x + sample[sx],
						y + sample[sy], x0, y0, x1, y1, x2, y2);
				}
			}
			if (covered == 0) {
				continue;
			}
			size_t index = (size_t)y * size + x;
			uint32_t alpha = (uint32_t)(covered * 255 + 2) / 4;
			uint32_t old_alpha = pixels[index] >> 24;
			uint32_t out_alpha = alpha +
				(old_alpha * (255 - alpha) + 127) / 255;
			/* The glyphs are black, so the premultiplied RGB channels are 0. */
			pixels[index] = out_alpha << 24;
		}
	}
}

/* A transparent-background bold double-arrow resize cursor. No square
 * background/border: just the arrow so it looks like a normal resize cursor. */
static struct wlr_buffer *resize_cursor_buffer_create(int direction) {
	const int size = 28;
	struct polluxdesk_shadow_buffer *buf = calloc(1, sizeof(*buf));
	if (buf == NULL) {
		return NULL;
	}
	buf->pixels = calloc((size_t)size * size, sizeof(uint32_t));
	if (buf->pixels == NULL) {
		free(buf);
		return NULL;
	}
	uint32_t *p = buf->pixels;
	const uint32_t black = 0xFF000000u;

	if (direction == POLLUXDESK_RESIZE_CURSOR_H) {
		cursor_draw_line(p, size, 6, 14, 21, 14, 3, black);
		cursor_fill_triangle(p, size, 4, 14, 10, 9, 10, 19, black);
		cursor_fill_triangle(p, size, 23, 14, 17, 9, 17, 19, black);
	} else if (direction == POLLUXDESK_RESIZE_CURSOR_V) {
		cursor_draw_line(p, size, 14, 6, 14, 21, 3, black);
		cursor_fill_triangle(p, size, 14, 4, 9, 10, 19, 10, black);
		cursor_fill_triangle(p, size, 14, 23, 9, 17, 19, 17, black);
	} else if (direction == POLLUXDESK_RESIZE_CURSOR_NWSE) {
		/* Keep the diagonal tips at the ends, with the shaft tucked slightly
		 * under each arrowhead just like the horizontal cursor. */
		cursor_draw_line(p, size, 9, 9, 19, 19, 3, black);
		cursor_fill_triangle(p, size, 7, 7, 15, 8, 8, 15, black);
		cursor_fill_triangle(p, size, 21, 21, 13, 20, 20, 13, black);
	} else {
		cursor_draw_line(p, size, 19, 9, 9, 19, 3, black);
		cursor_fill_triangle(p, size, 21, 7, 13, 8, 20, 15, black);
		cursor_fill_triangle(p, size, 7, 21, 8, 13, 15, 20, black);
	}

	wlr_buffer_init(&buf->base, &shadow_buffer_impl, size, size);
	return &buf->base;
}

/* Black symbols shown over a traffic light only while its button is hovered. */
static struct wlr_buffer *titlebar_button_glyph_buffer_create(int button) {
	const int size = POLLUXDESK_BUTTON_SIZE;
	struct polluxdesk_shadow_buffer *buf = calloc(1, sizeof(*buf));
	if (buf == NULL) {
		return NULL;
	}
	buf->pixels = calloc((size_t)size * size, sizeof(uint32_t));
	if (buf->pixels == NULL) {
		free(buf);
		return NULL;
	}
	const uint32_t black = 0xFF000000u;
	uint32_t *pixels = buf->pixels;
	/* The symbols were authored on a 16px grid centred on 8,8; map them onto
	 * the actual button so the glyphs stay centred at any size. */
	const double s = (double)size / 16.0;
	const double c = (double)size / 2.0;
	#define GX(v) (((v) - 8.0) * s + c)
	if (button == POLLUXDESK_BUTTON_CLOSE) {
		cursor_draw_line(pixels, size, GX(5), GX(5), GX(10), GX(10), 2, black);
		cursor_draw_line(pixels, size, GX(10), GX(5), GX(5), GX(10), 2, black);
	} else if (button == POLLUXDESK_BUTTON_MINIMIZE) {
		cursor_draw_line(pixels, size, GX(5), GX(8), GX(10), GX(8), 2, black);
	} else {
		/* Two centered solid triangles, mirrored around the button center. */
		cursor_fill_triangle_antialiased(pixels, size,
			GX(4.5), GX(4.5), GX(4.5), GX(8.5), GX(8.5), GX(4.5));
		cursor_fill_triangle_antialiased(pixels, size,
			GX(10.5), GX(10.5), GX(10.5), GX(6.5), GX(6.5), GX(10.5));
	}
	#undef GX
	wlr_buffer_init(&buf->base, &shadow_buffer_impl, size, size);
	return &buf->base;
}

/* ---------------------------------------------------------------------------
 * Input method: zwp_text_input_v3 + pinyin
 *
 * dui's text fields compose pinyin themselves (common/PolluxIme.h), which is
 * why 拼音 worked in Settings and Spotlight but nowhere else: a GTK, Qt or
 * Chromium window never sees those text controls, and dui's Wayland backend
 * does not speak the text-input protocol.  For every other client the input
 * method has to live in the compositor, and on Wayland that means
 * zwp_text_input_v3: the client's text field says "I am a text input", the
 * compositor takes the keystrokes while a composition is in progress, draws
 * the candidates, and sends the chosen text back.
 *
 * The dictionary is the same one the dui controls use -- pinyin_table.h is
 * generated from common/PolluxPinyinData.h by scripts/gen-pinyin-table.py --
 * and the input source is the same setting (input_source in
 * ~/.config/polluxdesk/settings.conf), so the menu bar's 拼/A button,
 * Settings, Ctrl+Space and this engine all agree.
 *
 * Scope: this covers every client that implements text-input-v3 (Chromium and
 * Electron, GTK, Qt, Firefox).  Terminals such as wayst neither implement it
 * nor take text any other way, so they still see plain keys -- 终端里打中文
 * needs the terminal to grow text-input support, not the compositor.
 * -------------------------------------------------------------------------*/
#include "pinyin_table.h"

#define IME_MAX_BUFFER 32
#define IME_PANEL_HEIGHT 44
#define IME_PANEL_PADDING 12
#define IME_FONT_PX 16

struct ime_entry {
	const char *key;
	const char *values;
	size_t key_len;
};

static struct ime_entry *g_ime_entries;
static size_t g_ime_entry_count;
static char *g_ime_table;

/* Open-addressed index over g_ime_entries.  The old linear scan was fine for
 * 12000 keys but not for the 40000 the desktop ships now: every keystroke
 * segments the buffer and misses, and each miss walked the whole table. */
#define IME_HASH_SIZE (1u << 17)
static uint32_t *g_ime_buckets;   /* index into g_ime_entries, plus one; 0 = empty */

static uint32_t ime_hash(const char *key, size_t len) {
	uint32_t hash = 2166136261u;   /* FNV-1a */
	for (size_t i = 0; i < len; ++i) {
		hash ^= (unsigned char)key[i];
		hash *= 16777619u;
	}
	return hash;
}

static void ime_dictionary_index(void) {
	if (g_ime_buckets != NULL || g_ime_entries == NULL) {
		return;
	}
	g_ime_buckets = calloc(IME_HASH_SIZE, sizeof(*g_ime_buckets));
	if (g_ime_buckets == NULL) {
		return;
	}
	const size_t mask = IME_HASH_SIZE - 1;
	for (size_t i = 0; i < g_ime_entry_count; ++i) {
		size_t slot = ime_hash(g_ime_entries[i].key,
			g_ime_entries[i].key_len) & mask;
		while (g_ime_buckets[slot] != 0) {
			slot = (slot + 1) & mask;
		}
		g_ime_buckets[slot] = (uint32_t)(i + 1);
	}
}

static void ime_dictionary_init(void) {
	if (g_ime_entries != NULL) {
		return;
	}
	g_ime_table = strdup(kPinyinTable);
	if (g_ime_table == NULL) {
		return;
	}
	size_t lines = 1;
	for (const char *p = g_ime_table; *p != '\0'; ++p) {
		if (*p == '\n') {
			++lines;
		}
	}
	g_ime_entries = calloc(lines, sizeof(*g_ime_entries));
	if (g_ime_entries == NULL) {
		free(g_ime_table);
		g_ime_table = NULL;
		return;
	}
	char *line = g_ime_table;
	while (line != NULL && *line != '\0') {
		char *end = strchr(line, '\n');
		if (end != NULL) {
			*end = '\0';
		}
		char *equals = strchr(line, '=');
		if (equals != NULL && equals != line) {
			*equals = '\0';
			g_ime_entries[g_ime_entry_count].key = line;
			g_ime_entries[g_ime_entry_count].values = equals + 1;
			g_ime_entries[g_ime_entry_count].key_len =
				(size_t)(equals - line);
			++g_ime_entry_count;
		}
		line = end != NULL ? end + 1 : NULL;
	}
}

static const char *ime_lookup(const char *key, size_t len) {
	ime_dictionary_init();
	ime_dictionary_index();
	if (g_ime_buckets == NULL) {
		return NULL;
	}
	const size_t mask = IME_HASH_SIZE - 1;
	size_t slot = ime_hash(key, len) & mask;
	for (;;) {
		const uint32_t ref = g_ime_buckets[slot];
		if (ref == 0) {
			return NULL;
		}
		const struct ime_entry *entry = &g_ime_entries[ref - 1];
		if (entry->key_len == len &&
				memcmp(entry->key, key, len) == 0) {
			return entry->values;
		}
		slot = (slot + 1) & mask;
	}
}

/* Copy the space-separated candidates of one dictionary row into `out`. */
static void ime_collect_values(const char *values,
		char out[][IME_CANDIDATE_BYTES], int *count, int max) {
	const char *p = values;
	while (*p != '\0' && *count < max) {
		while (*p == ' ') {
			++p;
		}
		const char *start = p;
		while (*p != '\0' && *p != ' ') {
			++p;
		}
		const size_t len = (size_t)(p - start);
		if (len == 0 || len >= IME_CANDIDATE_BYTES) {
			continue;
		}
		bool duplicate = false;
		for (int i = 0; i < *count; ++i) {
			if (strlen(out[i]) == len && memcmp(out[i], start, len) == 0) {
				duplicate = true;
				break;
			}
		}
		if (!duplicate) {
			memcpy(out[*count], start, len);
			out[*count][len] = '\0';
			++(*count);
		}
	}
}

/* Cover the whole buffer with dictionary keys, fewest pieces first, and join
 * their most common characters: "nihao" -> 你好 even when the table has no
 * entry for the whole word. */
static void ime_collect_segmented(const char *buffer,
		char out[][IME_CANDIDATE_BYTES], int *count, int max) {
	const size_t n = strlen(buffer);
	if (n == 0 || n > 24) {
		return;
	}
	const size_t inf = 1000;
	/* Keys run up to 24 letters, so a shorter piece limit would never match
	 * 今天 ("jintian") and the split fell back to single syllables. */
	const size_t max_piece = 24;
	size_t best[25];
	size_t from[25];
	for (size_t i = 0; i <= n; ++i) {
		best[i] = inf;
		from[i] = 0;
	}
	best[0] = 0;
	for (size_t i = 0; i < n; ++i) {
		if (best[i] >= inf) {
			continue;
		}
		for (size_t len = max_piece; len >= 1; --len) {
			if (i + len > n || ime_lookup(buffer + i, len) == NULL) {
				continue;
			}
			/* Fewer pieces win; on a tie the earlier, longer piece wins,
			 * so "jintiantianqi" is 今天+天气 rather than 进+天体+暗器. */
			if (best[i] + 1 < best[i + len]) {
				best[i + len] = best[i] + 1;
				from[i + len] = len;
			}
		}
	}
	if (best[n] >= inf) {
		return;
	}
	/* Walk the split from the back (that is how `from` is filled), but emit
	 * the pieces in reading order: appending while walking backwards produced
	 * 吗好你 for nihaoma. */
	const char *pieces[25];
	size_t lengths[25];
	int piece_count = 0;
	size_t at = n;
	while (at > 0) {
		const size_t len = from[at];
		if (len == 0 || piece_count >= 25) {
			return;
		}
		const char *values = ime_lookup(buffer + at - len, len);
		if (values == NULL) {
			return;
		}
		pieces[piece_count] = values;
		lengths[piece_count] = len;
		++piece_count;
		at -= len;
	}
	char joined[128] = "";
	size_t joined_len = 0;
	for (int index = piece_count - 1; index >= 0; --index) {
		const char *p = pieces[index];
		while (*p == ' ') {
			++p;
		}
		const char *start = p;
		while (*p != '\0' && *p != ' ') {
			++p;
		}
		const size_t piece = (size_t)(p - start);
		if (joined_len + piece + 1 >= sizeof(joined)) {
			return;
		}
		memcpy(joined + joined_len, start, piece);
		joined_len += piece;
		joined[joined_len] = '\0';
	}
	if (joined_len == 0) {
		return;
	}
	for (int i = 0; i < *count; ++i) {
		if (strcmp(out[i], joined) == 0) {
			return;
		}
	}
	if (*count < max) {
		snprintf(out[*count], IME_CANDIDATE_BYTES, "%s", joined);
		++(*count);
	}
}

static int ime_candidates_for(const char *buffer,
		char out[][IME_CANDIDATE_BYTES], int max) {
	int count = 0;
	const char *values = ime_lookup(buffer, strlen(buffer));
	if (values != NULL) {
		ime_collect_values(values, out, &count, max);
	}
	ime_collect_segmented(buffer, out, &count, max);
	return count;
}

/* -- the input source, shared with the desktop through settings.conf -------- */

static void ime_settings_path(char *path, size_t size) {
	const char *home = getenv("HOME");
	if (home == NULL) {
		path[0] = '\0';
		return;
	}
	snprintf(path, size, "%s/.config/polluxdesk/settings.conf", home);
}

static bool ime_input_source_is_pinyin(void) {
	char path[1024];
	ime_settings_path(path, sizeof(path));
	if (path[0] == '\0') {
		return false;
	}
	FILE *file = fopen(path, "r");
	if (file == NULL) {
		return false;
	}
	bool pinyin = false;
	char line[256];
	while (fgets(line, sizeof(line), file) != NULL) {
		if (strncmp(line, "input_source=", 13) == 0) {
			char value[32] = "";
			sscanf(line + 13, "%31s", value);
			pinyin = strcmp(value, "en") != 0;
		}
	}
	fclose(file);
	return pinyin;
}

/* Rewrite one key in settings.conf the same way dui's SaveKey does: read all,
 * replace, write a sibling, rename.  Both the desktop and this engine stat the
 * file, so the change is picked up within a second on either side. */
static void ime_write_input_source(bool pinyin) {
	const char *home = getenv("HOME");
	if (home == NULL) {
		return;
	}
	char dir[1024];
	char path[1100];
	char temp[1200];
	snprintf(dir, sizeof(dir), "%s/.config/polluxdesk", home);
	mkdir(dir, 0755);
	snprintf(path, sizeof(path), "%s/settings.conf", dir);
	snprintf(temp, sizeof(temp), "%s/settings.conf.ime", dir);

	FILE *in = fopen(path, "r");
	FILE *out = fopen(temp, "w");
	if (out == NULL) {
		if (in != NULL) {
			fclose(in);
		}
		return;
	}
	bool replaced = false;
	char line[256];
	if (in != NULL) {
		while (fgets(line, sizeof(line), in) != NULL) {
			if (strncmp(line, "input_source=", 13) == 0) {
				fprintf(out, "input_source=%s\n",
					pinyin ? "pinyin" : "en");
				replaced = true;
			} else {
				fputs(line, out);
			}
		}
		fclose(in);
	}
	if (!replaced) {
		fprintf(out, "input_source=%s\n", pinyin ? "pinyin" : "en");
	}
	fflush(out);
	fsync(fileno(out));
	fclose(out);
	rename(temp, path);
}

/* -- candidate strip ------------------------------------------------------- */

static struct polluxdesk_toplevel *ime_toplevel_for_surface(
		struct polluxdesk_server *server, struct wlr_surface *surface) {
	struct polluxdesk_toplevel *toplevel;
	wl_list_for_each(toplevel, &server->toplevels, link) {
		if (toplevel->xdg_toplevel != NULL &&
				toplevel->xdg_toplevel->base != NULL &&
				toplevel->xdg_toplevel->base->surface == surface) {
			return toplevel;
		}
	}
	return NULL;
}

/* wlroots asserts that enter is only sent to a text input that is not already
 * on a surface, so a move has to be a leave followed by an enter. */
static void ime_text_input_enter(struct wlr_text_input_v3 *text_input,
		struct wlr_surface *surface) {
	if (text_input->focused_surface == surface) {
		return;
	}
	if (text_input->focused_surface != NULL) {
		wlr_text_input_v3_send_leave(text_input);
	}
	wlr_text_input_v3_send_enter(text_input, surface);
}

static int ime_page_count(const struct polluxdesk_server *server);

static void ime_popup_ensure(struct polluxdesk_server *server) {
	if (server->ime_tree != NULL) {
		return;
	}
	struct wlr_scene_tree *tree =
		wlr_scene_tree_create(&server->scene->tree);
	if (tree == NULL) {
		return;
	}
	server->ime_tree = tree;
	server->ime_panel = wlr_scene_buffer_create(tree, NULL);
	for (int i = 0; i < IME_MAX_CANDIDATES; ++i) {
		server->ime_labels[i] = wlr_scene_buffer_create(tree, NULL);
	}
	server->ime_page_label = wlr_scene_buffer_create(tree, NULL);
	wlr_scene_node_set_enabled(&tree->node, false);
}

static void ime_popup_hide(struct polluxdesk_server *server) {
	if (server->ime_tree != NULL) {
		wlr_scene_node_set_enabled(&server->ime_tree->node, false);
	}
}

static void ime_popup_show(struct polluxdesk_server *server) {
	struct polluxdesk_text_input *target = server->ime_target;
	if (target == NULL || server->ime_candidate_count == 0 ||
			target->wlr->focused_surface == NULL) {
		ime_popup_hide(server);
		return;
	}
	ime_popup_ensure(server);
	if (server->ime_tree == NULL || server->ime_panel == NULL) {
		return;
	}

	struct wlr_buffer *labels[IME_MAX_CANDIDATES] = { 0 };
	int widths[IME_MAX_CANDIDATES] = { 0 };
	int content = 0;
	char text[96];
	for (int i = 0; i < server->ime_candidate_count; ++i) {
		snprintf(text, sizeof(text), "%d %s", i + 1,
			server->ime_candidates[i]);
		if (i == server->ime_selected) {
			labels[i] = text_buffer_create(text, 10, 132, 255,
				IME_FONT_PX, 320);
		} else {
			labels[i] = text_buffer_create(text, 58, 58, 64,
				IME_FONT_PX, 320);
		}
		widths[i] = labels[i] != NULL ? labels[i]->width : 0;
		content += widths[i] + 14;
	}
	/* "2/5 +" at the end of the row: the page keys are only discoverable if
	 * the strip says there is more than one page.  The arrow points the way
	 * that is still available, so the last page does not promise a sixth. */
	struct wlr_buffer *page_label = NULL;
	const int page_total = ime_page_count(server);
	if (page_total > 1) {
		char page_text[48];
		snprintf(page_text, sizeof(page_text), "%d/%d %s",
			server->ime_page + 1, page_total,
			server->ime_page + 1 < page_total ? "+" : "-");
		page_label = text_buffer_create(page_text, 142, 142, 147,
			IME_FONT_PX - 4, 320);
	}
	const int width = content + (page_label != NULL ? page_label->width + 14 : 0)
		+ IME_PANEL_PADDING;
	const int height = IME_PANEL_HEIGHT;

	struct wlr_buffer *panel = rounded_panel_buffer_create(width, height);
	if (panel != NULL) {
		wlr_scene_buffer_set_buffer(server->ime_panel, panel);
		wlr_scene_node_set_position(&server->ime_panel->node,
			-POLLUXDESK_MENU_SHADOW, -POLLUXDESK_MENU_SHADOW);
		wlr_buffer_drop(panel);
	}
	int x = IME_PANEL_PADDING / 2;
	for (int i = 0; i < IME_MAX_CANDIDATES; ++i) {
		struct wlr_scene_buffer *label = server->ime_labels[i];
		if (label == NULL) {
			continue;
		}
		if (i >= server->ime_candidate_count || labels[i] == NULL) {
			wlr_scene_node_set_enabled(&label->node, false);
			if (labels[i] != NULL) {
				wlr_buffer_drop(labels[i]);
			}
			continue;
		}
		wlr_scene_buffer_set_buffer(label, labels[i]);
		const int label_h = labels[i]->height;
		const int label_y = (height - label_h) / 2;
		wlr_scene_node_set_position(&label->node, x,
			label_y > 0 ? label_y : 0);
		wlr_scene_node_set_enabled(&label->node, true);
		x += widths[i] + 14;
		wlr_buffer_drop(labels[i]);
	}
	if (server->ime_page_label != NULL) {
		if (page_label != NULL) {
			wlr_scene_buffer_set_buffer(server->ime_page_label, page_label);
			const int page_h = page_label->height;
			const int page_y = (height - page_h) / 2;
			wlr_scene_node_set_position(&server->ime_page_label->node, x,
				page_y > 0 ? page_y : 0);
			wlr_scene_node_set_enabled(&server->ime_page_label->node, true);
		} else {
			wlr_scene_node_set_enabled(&server->ime_page_label->node, false);
		}
	}
	if (page_label != NULL) {
		wlr_buffer_drop(page_label);
	}

	/* Anchor the strip under the caret the client reported. */
	struct wlr_box caret = target->wlr->current.cursor_rectangle;
	struct polluxdesk_toplevel *toplevel =
		ime_toplevel_for_surface(server, target->wlr->focused_surface);
	int anchor_x = 0;
	int anchor_y = 0;
	if (caret.width == 0 && caret.height == 0 && caret.x == 0 && caret.y == 0) {
		/* The client did not say where its caret is (some toolkits only send
		 * the rectangle after the first composition).  Put the strip under
		 * the pointer rather than in the window's top-left corner, which
		 * looked like the input method ignoring the text field. */
		anchor_x = (int)server->cursor->x;
		anchor_y = (int)server->cursor->y + 18;
		toplevel = NULL;
	}
	if (toplevel != NULL) {
		struct wlr_scene_tree *tree = toplevel->content_tree != NULL
			? toplevel->content_tree : toplevel->scene_tree;
		int left = 0, top = 0;
		wlr_scene_node_coords(&tree->node, &left, &top);
		anchor_x = left + caret.x;
		anchor_y = top + caret.y + (caret.height > 0 ? caret.height : 20) + 6;
	}
	struct wlr_box area;
	wlr_output_layout_get_box(server->output_layout, NULL, &area);
	if (anchor_x + width > area.x + area.width - 8) {
		anchor_x = area.x + area.width - width - 8;
	}
	if (anchor_x < area.x + 8) {
		anchor_x = area.x + 8;
	}
	if (anchor_y + height > area.y + area.height - 8) {
		anchor_y = anchor_y - height - (caret.height > 0 ? caret.height : 20) - 12;
	}
	if (anchor_y < area.y + 8) {
		anchor_y = area.y + 8;
	}

	wlr_scene_node_set_position(&server->ime_tree->node, anchor_x, anchor_y);
	wlr_scene_node_raise_to_top(&server->ime_tree->node);
	wlr_scene_node_set_enabled(&server->ime_tree->node, true);
}

/* -- composition ----------------------------------------------------------- */

static void ime_cancel(struct polluxdesk_server *server) {
	const bool was_composing = server->ime_buffer_len > 0;
	server->ime_buffer_len = 0;
	server->ime_buffer[0] = '\0';
	server->ime_total = 0;
	server->ime_page = 0;
	server->ime_candidate_count = 0;
	server->ime_selected = 0;
	ime_popup_hide(server);
	if (was_composing && server->ime_target != NULL) {
		wlr_text_input_v3_send_preedit_string(server->ime_target->wlr,
			"", 0, 0);
		wlr_text_input_v3_send_done(server->ime_target->wlr);
	}
}

/* Copy the page the strip is on out of the full list.  The digit row and the
 * chip highlight index into this slice, so both always mean "what is shown". */
static void ime_page_slice(struct polluxdesk_server *server) {
	const int first = server->ime_page * IME_MAX_CANDIDATES;
	int count = server->ime_total - first;
	if (count < 0) {
		count = 0;
	}
	if (count > IME_MAX_CANDIDATES) {
		count = IME_MAX_CANDIDATES;
	}
	for (int i = 0; i < count; ++i) {
		snprintf(server->ime_candidates[i], IME_CANDIDATE_BYTES, "%s",
			server->ime_all[first + i]);
	}
	server->ime_candidate_count = count;
	server->ime_selected = 0;
}

static int ime_page_count(const struct polluxdesk_server *server) {
	return (server->ime_total + IME_MAX_CANDIDATES - 1) / IME_MAX_CANDIDATES;
}

static void ime_page_set(struct polluxdesk_server *server, int page) {
	if (page < 0 || page >= ime_page_count(server) ||
			page == server->ime_page) {
		return;
	}
	server->ime_page = page;
	ime_page_slice(server);
	wlr_log(WLR_DEBUG, "ime: page %d/%d for \"%s\"",
		page + 1, ime_page_count(server), server->ime_buffer);
	ime_popup_show(server);
}

static void ime_page_next(struct polluxdesk_server *server) {
	ime_page_set(server, server->ime_page + 1);
}

static void ime_page_prev(struct polluxdesk_server *server) {
	ime_page_set(server, server->ime_page - 1);
}

static void ime_refresh(struct polluxdesk_server *server) {
	server->ime_total = ime_candidates_for(server->ime_buffer,
		server->ime_all, IME_MAX_ALL);
	/* A new buffer starts on the first page: keeping the old page would show
	 * "3/5" of a list that no longer exists. */
	server->ime_page = 0;
	ime_page_slice(server);
	wlr_log(WLR_DEBUG, "ime: \"%s\" -> %d candidates", server->ime_buffer,
		server->ime_total);
	if (server->ime_target != NULL) {
		wlr_text_input_v3_send_preedit_string(server->ime_target->wlr,
			server->ime_buffer, (int32_t)server->ime_buffer_len,
			(int32_t)server->ime_buffer_len);
		wlr_text_input_v3_send_done(server->ime_target->wlr);
	}
	ime_popup_show(server);
}

static void ime_commit_selected(struct polluxdesk_server *server) {
	char text[IME_CANDIDATE_BYTES] = "";
	if (server->ime_candidate_count > 0) {
		snprintf(text, sizeof(text), "%s",
			server->ime_candidates[server->ime_selected]);
	} else {
		/* Nothing matched: commit the letters instead of swallowing them. */
		snprintf(text, sizeof(text), "%s", server->ime_buffer);
	}
	wlr_log(WLR_DEBUG, "ime: commit \"%s\"", text);
	struct polluxdesk_text_input *target = server->ime_target;
	server->ime_buffer_len = 0;
	server->ime_buffer[0] = '\0';
	server->ime_total = 0;
	server->ime_page = 0;
	server->ime_candidate_count = 0;
	server->ime_selected = 0;
	ime_popup_hide(server);
	if (target != NULL && text[0] != '\0') {
		wlr_text_input_v3_send_preedit_string(target->wlr, "", 0, 0);
		wlr_text_input_v3_send_commit_string(target->wlr, text);
		wlr_text_input_v3_send_done(target->wlr);
	}
}

/* Pick the text input that belongs to the surface holding keyboard focus. */
static void ime_sync_focus(struct polluxdesk_server *server) {
	struct wlr_surface *surface = server->seat != NULL
		? server->seat->keyboard_state.focused_surface : NULL;
	struct polluxdesk_text_input *match = NULL;
	if (surface != NULL) {
		struct wl_client *client = wl_resource_get_client(surface->resource);
		struct polluxdesk_text_input *candidate;
		wl_list_for_each(candidate, &server->text_inputs, link) {
			if (wl_resource_get_client(candidate->wlr->resource) != client) {
				continue;
			}
			/* Tell the client which surface a focused field is on.  Chromium
			 * only sends `enable` after it knows (it commits surrounding text
			 * first), so the enter cannot wait for the enable. */
			ime_text_input_enter(candidate->wlr, surface);
			if (candidate->wlr->pending_enabled && match == NULL) {
				match = candidate;
			}
		}
	}
	if (match == server->ime_target) {
		if (match != NULL) {
			ime_popup_show(server);
		}
		return;
	}
	ime_cancel(server);
	if (server->ime_target != NULL &&
			server->ime_target->wlr->focused_surface != NULL) {
		wlr_text_input_v3_send_leave(server->ime_target->wlr);
	}
	server->ime_target = match;
	wlr_log(WLR_DEBUG, "ime: target %s (surface %p)", match != NULL ? "set" : "none", (void *)surface);
	if (match != NULL) {
		ime_text_input_enter(match->wlr, surface);
	}
}

static void text_input_handle_enable(struct wl_listener *listener, void *data) {
	struct polluxdesk_text_input *text_input =
		wl_container_of(listener, text_input, enable);
	wlr_log(WLR_DEBUG, "ime: enable request");
	ime_sync_focus(text_input->server);
}

static void text_input_handle_commit(struct wl_listener *listener, void *data) {
	struct polluxdesk_text_input *text_input =
		wl_container_of(listener, text_input, commit);
	ime_sync_focus(text_input->server);
}

static void text_input_handle_disable(struct wl_listener *listener, void *data) {
	struct polluxdesk_text_input *text_input =
		wl_container_of(listener, text_input, disable);
	wlr_log(WLR_DEBUG, "ime: disable request");
	if (text_input->server->ime_target == text_input) {
		ime_cancel(text_input->server);
		text_input->server->ime_target = NULL;
	}
}

static void text_input_handle_destroy(struct wl_listener *listener, void *data) {
	struct polluxdesk_text_input *text_input =
		wl_container_of(listener, text_input, destroy);
	if (text_input->server->ime_target == text_input) {
		ime_cancel(text_input->server);
		text_input->server->ime_target = NULL;
	}
	wl_list_remove(&text_input->enable.link);
	wl_list_remove(&text_input->commit.link);
	wl_list_remove(&text_input->disable.link);
	wl_list_remove(&text_input->destroy.link);
	wl_list_remove(&text_input->link);
	free(text_input);
}

static void server_new_text_input(struct wl_listener *listener, void *data) {
	struct polluxdesk_server *server =
		wl_container_of(listener, server, new_text_input);
	struct wlr_text_input_v3 *wlr_text_input = data;
	struct polluxdesk_text_input *text_input = calloc(1, sizeof(*text_input));
	if (text_input == NULL) {
		return;
	}
	text_input->server = server;
	text_input->wlr = wlr_text_input;
	wlr_log(WLR_DEBUG, "ime: text input created (%p)", (void *)wlr_text_input);
	text_input->enable.notify = text_input_handle_enable;
	wl_signal_add(&wlr_text_input->events.enable, &text_input->enable);
	text_input->commit.notify = text_input_handle_commit;
	wl_signal_add(&wlr_text_input->events.commit, &text_input->commit);
	text_input->disable.notify = text_input_handle_disable;
	wl_signal_add(&wlr_text_input->events.disable, &text_input->disable);
	text_input->destroy.notify = text_input_handle_destroy;
	wl_signal_add(&wlr_text_input->events.destroy, &text_input->destroy);
	wl_list_insert(&server->text_inputs, &text_input->link);
}

/* -- key handling ---------------------------------------------------------- */

static bool ime_handle_key(struct polluxdesk_server *server,
		struct polluxdesk_keyboard *keyboard,
		struct wlr_keyboard_key_event *event, uint32_t keycode,
		const xkb_keysym_t *syms, int nsyms) {
	(void)syms;
	(void)nsyms;
	if (server->ime_target == NULL ||
			event->state != WL_KEYBOARD_KEY_STATE_PRESSED) {
		return false;
	}
	struct wlr_keyboard *wlr_keyboard = keyboard->wlr_keyboard;
	const uint32_t modifiers = wlr_keyboard_get_modifiers(wlr_keyboard);
	const xkb_keysym_t sym =
		xkb_state_key_get_one_sym(wlr_keyboard->xkb_state, keycode);
	const bool pinyin = ime_input_source_is_pinyin();

	if ((modifiers & WLR_MODIFIER_CTRL) && sym == XKB_KEY_space) {
		ime_cancel(server);
		ime_write_input_source(!pinyin);
		wlr_log(WLR_INFO, "input source -> %s",
			!pinyin ? "pinyin" : "en");
		return true;
	}
	if ((modifiers & (WLR_MODIFIER_CTRL | WLR_MODIFIER_ALT |
			WLR_MODIFIER_LOGO)) != 0) {
		if (server->ime_buffer_len > 0) {
			ime_cancel(server);
		}
		return false;
	}
	if (!pinyin) {
		if (server->ime_buffer_len > 0) {
			ime_cancel(server);
		}
		return false;
	}

	/* Shift is the first half of '+' (the page key), and Caps Lock is not
	 * text either: a modifier press must not commit the composition, or
	 * paging with Shift+'=' would end the word before '=' arrives. */
	switch (sym) {
	case XKB_KEY_Shift_L:
	case XKB_KEY_Shift_R:
	case XKB_KEY_Control_L:
	case XKB_KEY_Control_R:
	case XKB_KEY_Alt_L:
	case XKB_KEY_Alt_R:
	case XKB_KEY_Super_L:
	case XKB_KEY_Super_R:
	case XKB_KEY_Caps_Lock:
	case XKB_KEY_Num_Lock:
		return false;
	default:
		break;
	}

	int letter = -1;
	if (sym >= XKB_KEY_a && sym <= XKB_KEY_z) {
		letter = (int)(sym - XKB_KEY_a);
	} else if (sym >= XKB_KEY_A && sym <= XKB_KEY_Z) {
		letter = (int)(sym - XKB_KEY_A);
	}
	if (letter >= 0) {
		if (server->ime_buffer_len + 1 < sizeof(server->ime_buffer)) {
			server->ime_buffer[server->ime_buffer_len++] =
				(char)('a' + letter);
			server->ime_buffer[server->ime_buffer_len] = '\0';
			server->ime_selected = 0;
			ime_refresh(server);
		}
		return true;
	}

	if (server->ime_buffer_len == 0) {
		return false;
	}
	switch (sym) {
	case XKB_KEY_space:
	case XKB_KEY_Return:
	case XKB_KEY_KP_Enter:
		ime_commit_selected(server);
		return true;
	case XKB_KEY_BackSpace:
		server->ime_buffer[--server->ime_buffer_len] = '\0';
		if (server->ime_buffer_len == 0) {
			ime_cancel(server);
		} else {
			server->ime_selected = 0;
			ime_refresh(server);
		}
		return true;
	case XKB_KEY_Tab:
	case XKB_KEY_Right:
		if (server->ime_candidate_count > 0) {
			server->ime_selected =
				(server->ime_selected + 1) % server->ime_candidate_count;
			ime_popup_show(server);
		}
		return true;
	/* Paging.  '=' and Shift+'=' (plus) both arrive as their own keysyms
	 * here; the keypad variants are included for completeness. */
	case XKB_KEY_plus:
	case XKB_KEY_equal:
	case XKB_KEY_KP_Add:
	case XKB_KEY_Page_Down:
		ime_page_next(server);
		return true;
	case XKB_KEY_minus:
	case XKB_KEY_KP_Subtract:
	case XKB_KEY_Page_Up:
		ime_page_prev(server);
		return true;
	case XKB_KEY_Escape:
		ime_cancel(server);
		return true;
	default:
		break;
	}
	if (sym >= XKB_KEY_1 && sym <= XKB_KEY_9) {
		const int index = (int)(sym - XKB_KEY_1);
		if (index < server->ime_candidate_count) {
			server->ime_selected = index;
		}
		ime_commit_selected(server);
		return true;
	}
	/* Punctuation and shortcuts: finish the word, then let the key through. */
	ime_commit_selected(server);
	return false;
}

/* One rounded-window corner mask. Each pixel reproduces what would actually
 * be visible behind the window at that spot - the wallpaper gradient dimmed
 * by the window's own drop shadow (same blur/max-alpha/falloff model as
 * shadow_buffer_create) - so the rounded corners blend seamlessly with the
 * soft shadow instead of showing flat wallpaper squares.
 * corner: 0=TL, 1=TR, 2=BL, 3=BR. abs_y is the absolute output Y of the
 * corner patch (the wallpaper is a vertical gradient). */
static struct wlr_buffer *corner_mask_buffer_create(
		struct polluxdesk_server *server, int radius, int corner, int abs_y,
		int shadow_alpha) {
	struct polluxdesk_shadow_buffer *buf = calloc(1, sizeof(*buf));
	if (buf == NULL) {
		return NULL;
	}
	buf->pixels = calloc((size_t)radius * radius, sizeof(uint32_t));
	if (buf->pixels == NULL) {
		free(buf);
		return NULL;
	}
	/* Quarter-circle center in texture-local coordinates. */
	float cx = (corner == 0 || corner == 2) ? (float)radius : 0.0f;
	float cy = (corner == 0 || corner == 1) ? (float)radius : 0.0f;
	const float blur = (float)POLLUXDESK_SHADOW_BLUR;
	const float max_shadow_a = (float)shadow_alpha / 255.0f;
	for (int y = 0; y < radius; ++y) {
		uint32_t bg = background_color_at(server, abs_y + y);
		for (int x = 0; x < radius; ++x) {
			float dx = (float)x + 0.5f - cx;
			float dy = (float)y + 0.5f - cy;
			float dist = sqrtf(dx * dx + dy * dy);
			/* Signed distance to the rounded outline: negative inside the
			 * window, positive in the hidden sliver outside it. */
			float d_out = dist - (float)radius;
			/* Coverage: anti-aliased ramp across the arc edge. */
			float cov = fminf(fmaxf(d_out + 0.5f, 0.0f), 1.0f);
			if (cov <= 0.0f) {
				continue;   /* inside the window: keep transparent */
			}
			/* Own-shadow alpha at this pixel (quadratic falloff). */
			float sa = 0.0f;
			if (d_out > 0.0f && d_out < blur) {
				float t = d_out / blur;
				sa = max_shadow_a * (1.0f - t) * (1.0f - t);
			}
			/* Opaque replacement of the backdrop ("wallpaper under black
			 * shadow") so the real shadow beneath is never blended twice:
			 * only the 1px arc-edge ramp stays translucent for AA. */
			uint8_t va = (uint8_t)(cov * 255.0f + 0.5f);
			uint8_t vr = (uint8_t)(((bg >> 16) & 0xFF) * (1.0f - sa) * cov + 0.5f);
			uint8_t vg = (uint8_t)(((bg >> 8) & 0xFF) * (1.0f - sa) * cov + 0.5f);
			uint8_t vb = (uint8_t)((bg & 0xFF) * (1.0f - sa) * cov + 0.5f);
			buf->pixels[y * radius + x] =
				((uint32_t)va << 24) | ((uint32_t)vr << 16) |
				((uint32_t)vg << 8) | vb;
		}
	}
	wlr_buffer_init(&buf->base, &shadow_buffer_impl, radius, radius);
	return &buf->base;
}

/* Prefer the internal panel.  The list is filled in connector-discovery order
 * (wl_list_insert puts each new output at the front), so an external monitor
 * could otherwise decide the size of the desktop shell -- a 1280x800 HDMI
 * panel made the shell draw itself at 1280x800 on a 1920x1080 laptop panel,
 * leaving the titlebar and dock laid out for the wrong screen.  Fall back to
 * the list order when there is no eDP. */
static struct wlr_output *server_get_primary_output(struct polluxdesk_server *server) {
	if (wl_list_empty(&server->outputs)) {
		return NULL;
	}
	struct polluxdesk_output *output;
	wl_list_for_each(output, &server->outputs, link) {
		const char *name = output->wlr_output->name;
		if (name != NULL && strncmp(name, "eDP", 3) == 0) {
			return output->wlr_output;
		}
	}
	output = wl_container_of(server->outputs.next, output, link);
	return output->wlr_output;
}

static void server_get_output_box(struct polluxdesk_server *server, struct wlr_box *box) {
	box->x = 0;
	box->y = 0;
	box->width = 1280;
	box->height = 720;
	struct wlr_output *output = server_get_primary_output(server);
	if (output != NULL) {
		box->width = output->width;
		box->height = output->height;
	}
}

static void server_get_workarea_box(struct polluxdesk_server *server,
		struct wlr_box *box) {
	server_get_output_box(server, box);
	int output_bottom = box->y + box->height;
	box->y += POLLUXDESK_MENU_BAR_HEIGHT;
	int workarea_bottom = output_bottom - POLLUXDESK_DOCK_WORKAREA_HEIGHT;
	struct polluxdesk_toplevel *dock;
	wl_list_for_each(dock, &server->toplevels, link) {
		if (dock->is_dock && dock->dock_hit_box_valid) {
			workarea_bottom = dock->dock_hit_box.y -
				POLLUXDESK_MAXIMIZE_DOCK_GAP;
			break;
		}
	}
	box->height = workarea_bottom - box->y;
	if (box->height < 1) {
		box->height = 1;
	}
}

static struct wlr_buffer *maximize_preview_buffer_create(int width, int height) {
	struct polluxdesk_shadow_buffer *preview = calloc(1, sizeof(*preview));
	if (preview == NULL) {
		return NULL;
	}
	preview->pixels = calloc((size_t)width * height, sizeof(*preview->pixels));
	if (preview->pixels == NULL) {
		free(preview);
		return NULL;
	}

	const float cx = (float)width * 0.5f;
	const float cy = (float)height * 0.5f;
	const float half_w = (float)width * 0.5f;
	const float half_h = (float)height * 0.5f;
	const float radius = (float)POLLUXDESK_WINDOW_RADIUS;
	const float edge = (float)POLLUXDESK_MAXIMIZE_PREVIEW_BORDER;
	const float inner_shadow = (float)POLLUXDESK_MAXIMIZE_PREVIEW_SHADOW;
	const float outline_rgba[4] = { 0.94f, 0.96f, 1.0f, 0.56f };
	for (int y = 0; y < height; ++y) {
		for (int x = 0; x < width; ++x) {
			float d = rounded_rect_distance((float)x + 0.5f, (float)y + 0.5f,
				cx, cy, half_w, half_h, radius);
			uint8_t alpha = 0;
			uint8_t red = 0, green = 0, blue = 0;
			if (d <= 0.0f && d >= -edge) {
				alpha = (uint8_t)(outline_rgba[3] * 255.0f + 0.5f);
				red = (uint8_t)(outline_rgba[0] * outline_rgba[3] * 255.0f + 0.5f);
				green = (uint8_t)(outline_rgba[1] * outline_rgba[3] * 255.0f + 0.5f);
				blue = (uint8_t)(outline_rgba[2] * outline_rgba[3] * 255.0f + 0.5f);
			} else if (d < -edge && d >= -(edge + inner_shadow)) {
				float fade = 1.0f - (-d - edge) / inner_shadow;
				alpha = (uint8_t)(14.0f * fade + 0.5f);
			}
			preview->pixels[(size_t)y * width + x] = (uint32_t)alpha << 24 |
				(uint32_t)red << 16 | (uint32_t)green << 8 | blue;
		}
	}
	wlr_buffer_init(&preview->base, &shadow_buffer_impl, width, height);
	return &preview->base;
}

/* A translucent blue-gray, round-cornered glass plate behind the Dock icons.
 * The client reports the fitted bar bounds; keeping this as a compositor
 * buffer preserves the wallpaper instead of letting the fullscreen client
 * surface turn the bar into a flat white panel. */
static struct wlr_buffer *dock_glass_buffer_create(int width, int height,
		int radius) {
	struct polluxdesk_shadow_buffer *glass = calloc(1, sizeof(*glass));
	if (glass == NULL) {
		return NULL;
	}
	glass->pixels = calloc((size_t)width * height, sizeof(*glass->pixels));
	if (glass->pixels == NULL) {
		free(glass);
		return NULL;
	}
	if (radius < 1) { radius = 1; }
	if (radius > width / 2) { radius = width / 2; }
	if (radius > height / 2) { radius = height / 2; }

	const float cx = (float)width * 0.5f;
	const float cy = (float)height * 0.5f;
	const float half_w = (float)width * 0.5f;
	const float half_h = (float)height * 0.5f;
	const float top[4] = { 0.78f, 0.90f, 1.00f, 0.62f };
	const float bottom[4] = { 0.48f, 0.72f, 0.96f, 0.48f };
	for (int y = 0; y < height; ++y) {
		float t = height > 1 ? (float)y / (float)(height - 1) : 0.0f;
		for (int x = 0; x < width; ++x) {
			float d = rounded_rect_distance((float)x + 0.5f, (float)y + 0.5f,
				cx, cy, half_w, half_h, (float)radius);
			float coverage = fminf(fmaxf(0.5f - d, 0.0f), 1.0f);
			if (coverage <= 0.0f) {
				continue;
			}
			float alpha = (top[3] + (bottom[3] - top[3]) * t) * coverage;
			uint8_t a = (uint8_t)(alpha * 255.0f + 0.5f);
			uint8_t r = (uint8_t)((top[0] + (bottom[0] - top[0]) * t) *
				alpha * 255.0f + 0.5f);
			uint8_t g = (uint8_t)((top[1] + (bottom[1] - top[1]) * t) *
				alpha * 255.0f + 0.5f);
			uint8_t b = (uint8_t)((top[2] + (bottom[2] - top[2]) * t) *
				alpha * 255.0f + 0.5f);
			glass->pixels[(size_t)y * width + x] = (uint32_t)a << 24 |
				(uint32_t)r << 16 | (uint32_t)g << 8 | b;
		}
	}
	wlr_buffer_init(&glass->base, &shadow_buffer_impl, width, height);
	return &glass->base;
}

static void toplevel_update_dock_glass(struct polluxdesk_toplevel *dock) {
	if (!dock->is_dock || !dock->dock_hit_box_valid) {
		if (dock->dock_glass != NULL) {
			wlr_scene_node_set_enabled(&dock->dock_glass->node, false);
		}
		return;
	}
	if (dock->dock_glass == NULL) {
		dock->dock_glass = wlr_scene_buffer_create(
			dock->scene_tree, NULL);
		if (dock->dock_glass == NULL) {
			return;
		}
		dock->dock_glass->node.data = dock;
	}
	if (dock->dock_glass_width != dock->dock_hit_box.width ||
			dock->dock_glass_height != dock->dock_hit_box.height ||
			dock->dock_glass_radius != dock->dock_hit_radius) {
		struct wlr_buffer *buffer = dock_glass_buffer_create(
			dock->dock_hit_box.width, dock->dock_hit_box.height,
			dock->dock_hit_radius);
		if (buffer == NULL) {
			return;
		}
		wlr_scene_buffer_set_buffer(dock->dock_glass, buffer);
		wlr_buffer_drop(buffer);
		dock->dock_glass_width = dock->dock_hit_box.width;
		dock->dock_glass_height = dock->dock_hit_box.height;
		dock->dock_glass_radius = dock->dock_hit_radius;
	}
	wlr_scene_node_set_position(&dock->dock_glass->node,
		dock->dock_hit_box.x - (int)dock->scene_tree->node.x,
		dock->dock_hit_box.y - (int)dock->scene_tree->node.y);
	wlr_scene_node_set_enabled(&dock->dock_glass->node, true);
	/* The glass sits below client-drawn icons and dividers. */
	wlr_scene_node_lower_to_bottom(&dock->dock_glass->node);
}

static void server_set_maximize_preview(struct polluxdesk_server *server,
		bool visible) {
	if (!visible) {
		if (server->maximize_preview != NULL) {
			wlr_scene_node_set_enabled(&server->maximize_preview->node, false);
		}
		server->maximize_preview_active = false;
		return;
	}
	struct wlr_box workarea;
	server_get_workarea_box(server, &workarea);
	if (workarea.width <= POLLUXDESK_WINDOW_RADIUS * 2 ||
			workarea.height <= POLLUXDESK_WINDOW_RADIUS * 2) {
		return;
	}
	if (server->maximize_preview == NULL) {
		server->maximize_preview = wlr_scene_buffer_create(
			&server->scene->tree, NULL);
	}
	if (server->maximize_preview == NULL) {
		return;
	}
	if (server->maximize_preview_width != workarea.width ||
			server->maximize_preview_height != workarea.height) {
		struct wlr_buffer *buffer = maximize_preview_buffer_create(
			workarea.width, workarea.height);
		if (buffer == NULL) {
			return;
		}
		wlr_scene_buffer_set_buffer(server->maximize_preview, buffer);
		wlr_buffer_drop(buffer);
		server->maximize_preview_width = workarea.width;
		server->maximize_preview_height = workarea.height;
	}
	wlr_scene_node_set_position(&server->maximize_preview->node,
		workarea.x, workarea.y);
	wlr_scene_node_set_enabled(&server->maximize_preview->node, true);
	wlr_scene_node_raise_to_top(&server->maximize_preview->node);
	server->maximize_preview_active = true;
}

static bool toplevel_is_desktop_shell(struct polluxdesk_toplevel *toplevel) {
	const char *title = toplevel->xdg_toplevel->title;
	return title != NULL && strncmp(title, "PolluxOS Desktop", 16) == 0;
}

static bool toplevel_is_dock_shell(struct polluxdesk_toplevel *toplevel) {
	const char *title = toplevel->xdg_toplevel->title;
	return title != NULL && strncmp(title, "PolluxOS Dock", 13) == 0;
}

static bool toplevel_is_menu_bar(struct polluxdesk_toplevel *toplevel) {
	const char *title = toplevel->xdg_toplevel->title;
	return title != NULL && strncmp(title, "PolluxOS MenuBar", 16) == 0;
}

static bool toplevel_is_login_shell(struct polluxdesk_toplevel *toplevel) {
	const char *title = toplevel->xdg_toplevel->title;
	return title != NULL && strcmp(title, "PolluxOS") == 0;
}

/* The Launchpad app grid and Spotlight are borderless overlay windows that are
 * kept centered and pinned above all regular app windows (like real macOS
 * overlays). */
static bool toplevel_is_overlay(struct polluxdesk_toplevel *toplevel) {
	const char *title = toplevel->xdg_toplevel->title;
	return title != NULL &&
		(strcmp(title, "PolluxOS Launchpad") == 0 ||
		 strcmp(title, "PolluxOS Spotlight") == 0);
}

/* Currently-mapped Launchpad/Spotlight overlay in this server, if any. */
static struct polluxdesk_toplevel *server_get_overlay(
		struct polluxdesk_server *server) {
	struct polluxdesk_toplevel *toplevel;
	wl_list_for_each(toplevel, &server->toplevels, link) {
		if (toplevel->is_overlay && !toplevel->minimized) {
			return toplevel;
		}
	}
	return NULL;
}

/* Alt+Space toggles Spotlight, the way Cmd+Space does on macOS. It is spawned
 * by the compositor because the shell never receives the keyboard: the same
 * reason Spotlight itself is a separate window. The binary lives either in a
 * development build tree (POLLUXDESK_BINDIR, or the session's usual checkout)
 * or next to the compositor in /usr/local/bin. */
/* Directory the running compositor was started from. The session script
 * starts it by absolute path, so the sibling desktop binaries are there; this
 * lets Alt+Space find Spotlight in a development tree without hard-coding
 * $HOME or requiring POLLUXDESK_BINDIR. Filled in from argv[0] in main(). */
static char g_bindir[1024];

static void spawn_spotlight(struct polluxdesk_server *server) {
	struct polluxdesk_toplevel *overlay = server_get_overlay(server);
	if (overlay != NULL) {
		const char *title = overlay->xdg_toplevel->title;
		const bool is_spotlight = title != NULL &&
			strcmp(title, "PolluxOS Spotlight") == 0;
		wlr_xdg_toplevel_send_close(overlay->xdg_toplevel);
		if (is_spotlight) {
			return;   /* Alt+Space closes an open Spotlight */
		}
		/* Another overlay (the Launchpad) is closing; open Spotlight in its
		 * place instead of just dismissing it. */
	}

	const char *home = getenv("HOME");
	const char *bindir = getenv("POLLUXDESK_BINDIR");
	char path[1024] = { 0 };

	/* Next to the compositor first -- that is both the /usr/local/bin install
	 * and a development build tree. */
	if (g_bindir[0] != '\0') {
		snprintf(path, sizeof(path), "%s/polluxdesk_spotlight", g_bindir);
	}
	if ((path[0] == '\0' || access(path, X_OK) != 0) &&
			bindir != NULL && bindir[0] != '\0') {
		snprintf(path, sizeof(path), "%s/polluxdesk_spotlight", bindir);
	}
	if (path[0] == '\0' || access(path, X_OK) != 0) {
		snprintf(path, sizeof(path), "/usr/local/bin/polluxdesk_spotlight");
	}
	if (access(path, X_OK) != 0 && home != NULL && home[0] != '\0') {
		snprintf(path, sizeof(path), "%s/.local/bin/polluxdesk_spotlight",
			home);
	}
	if (access(path, X_OK) != 0) {
		wlr_log(WLR_ERROR, "Alt+Space: polluxdesk_spotlight not found "
			"(looked beside the compositor, in POLLUXDESK_BINDIR, "
			"/usr/local/bin and ~/.local/bin)");
		return;
	}

	pid_t pid = fork();
	if (pid == 0) {
		setsid();
		execl(path, path, (char *)NULL);
		_exit(127);
	}
}

static struct polluxdesk_toplevel *server_get_dock(
		struct polluxdesk_server *server) {
	struct polluxdesk_toplevel *toplevel;
	wl_list_for_each(toplevel, &server->toplevels, link) {
		if (toplevel->is_dock && !toplevel->minimized) {
			return toplevel;
		}
	}
	return NULL;
}

static struct polluxdesk_toplevel *server_get_desktop(
		struct polluxdesk_server *server) {
	struct polluxdesk_toplevel *toplevel;
	wl_list_for_each(toplevel, &server->toplevels, link) {
		if (toplevel->is_desktop && !toplevel->minimized) {
			return toplevel;
		}
	}
	return NULL;
}

static struct polluxdesk_toplevel *server_get_menu_bar(
		struct polluxdesk_server *server) {
	struct polluxdesk_toplevel *toplevel;
	wl_list_for_each(toplevel, &server->toplevels, link) {
		if (toplevel->is_menu_bar && !toplevel->minimized) {
			return toplevel;
		}
	}
	return NULL;
}

/* The compositor writes this once the login page is on screen. The logout path
 * in the shell waits for it before closing its window: the session is only taken
 * out of the picture together with the login page appearing, so closing earlier
 * left a bare wallpaper between the two. */
static void login_ready_marker_set(bool ready) {
	const char *runtime_dir = getenv("XDG_RUNTIME_DIR");
	if (runtime_dir == NULL || runtime_dir[0] == '\0') {
		return;
	}
	char path[1024];
	int length = snprintf(path, sizeof(path),
		"%s/polluxdesk-login-ready", runtime_dir);
	if (length < 0 || (size_t)length >= sizeof(path)) {
		return;
	}
	if (!ready) {
		unlink(path);
		return;
	}
	int fd = open(path, O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
	if (fd >= 0) {
		close(fd);
	}
}

static void desktop_ready_marker_set(bool ready) {
	const char *runtime_dir = getenv("XDG_RUNTIME_DIR");
	if (runtime_dir == NULL || runtime_dir[0] == '\0') {
		return;
	}
	char path[1024];
	int length = snprintf(path, sizeof(path),
		"%s/polluxdesk-desktop-ready", runtime_dir);
	if (length < 0 || (size_t)length >= sizeof(path)) {
		return;
	}
	if (!ready) {
		unlink(path);
		return;
	}
	int fd = open(path, O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
	if (fd >= 0) {
		close(fd);
	}
}

/* Whether the window ever committed a frame. surface->current.buffer cannot be
 * used for this: a client that acknowledges a configure with attach(NULL)
 * (dui does this between paints) clears it, while the committed frame is still
 * what the scene renders. */
static bool toplevel_has_buffer(struct polluxdesk_toplevel *toplevel) {
	return toplevel != NULL && toplevel->frames_painted >= 1;
}

static double toplevel_stamp_age(const struct timespec *stamp) {
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return (double)(now.tv_sec - stamp->tv_sec) +
		(double)((long)now.tv_nsec - (long)stamp->tv_nsec) / 1e9;
}

/* Time since the window's first buffer, or a large value before one arrives. */
static double toplevel_first_buffer_age(struct polluxdesk_toplevel *toplevel) {
	if (toplevel == NULL || !toplevel->has_first_buffer) {
		return 1e9;
	}
	return toplevel_stamp_age(&toplevel->first_buffer_at);
}

/* A window is "painted" once it committed a second frame: the first one is
 * usually just the bare window background (a flat dark frame), which is exactly
 * the flash that used to appear when logging in or out. The first frame is
 * accepted after a grace period anyway: a client that paints once and then
 * idles must not keep the transition (and the greeter, which waits for this
 * marker) waiting forever. */
static bool toplevel_painted(struct polluxdesk_toplevel *toplevel) {
	if (!toplevel_has_buffer(toplevel)) {
		return false;
	}
	if (toplevel->frames_painted >= 2) {
		return true;
	}
	return toplevel_first_buffer_age(toplevel) > 1.0;
}

static void server_update_desktop_ready_marker(
		struct polluxdesk_server *server) {
	/* The greeter wrapper kills the login client once this marker appears, so
	 * require the desktop, dock and menu bar to be painted: swapping to a
	 * desktop whose windows only have their bare background on screen is what
	 * made the login -> desktop transition flash. */
	struct polluxdesk_toplevel *desktop = server_get_desktop(server);
	struct polluxdesk_toplevel *dock = server_get_dock(server);
	struct polluxdesk_toplevel *menu_bar = server_get_menu_bar(server);
	/* The transition pump keeps the session's frame callbacks flowing while it
	 * paints out of the picture, so all three can be required here even though
	 * the login page is what is on screen. */
	/* The dock's frosted plate is drawn by the compositor, and it can only be
	 * drawn once the shell has announced the dock area (carried in the dock
	 * window title). Without that condition the swap could happen one frame
	 * before the plate exists, so the icons appeared on the bare wallpaper for
	 * a frame. */
	bool dock_glass_ready = dock == NULL ||
		(dock->dock_hit_box_valid && dock->dock_glass != NULL);
	bool desktop_ready = toplevel_has_buffer(desktop) &&
		toplevel_has_buffer(dock) && toplevel_has_buffer(menu_bar) &&
		dock_glass_ready;
	if (desktop_ready && server->session_started_at.tv_sec != 0) {
		/* Short settle after the shell windows painted and the dock plate
		 * exists, so nothing is still moving in the same frame as the reveal.
		 * The login page is unchanged while this waits, and the transition
		 * pump keeps the shell painting. */
		struct timespec now;
		clock_gettime(CLOCK_MONOTONIC, &now);
		double age = (double)(now.tv_sec - server->session_started_at.tv_sec) +
			(double)(now.tv_nsec - server->session_started_at.tv_nsec) / 1e9;
		if (age < POLLUXDESK_SESSION_SETTLE_SECONDS) {
			desktop_ready = false;
		}
	}
	if (desktop_ready) {
		wlr_log(WLR_INFO, "desktop ready marker set");
	}
	desktop_ready_marker_set(desktop_ready);
}

static struct polluxdesk_toplevel *server_get_login_shell(
		struct polluxdesk_server *server) {
	struct polluxdesk_toplevel *toplevel;
	wl_list_for_each(toplevel, &server->toplevels, link) {
		if (toplevel->is_login_shell && !toplevel->minimized) {
			return toplevel;
		}
	}
	return NULL;
}

static struct polluxdesk_toplevel *server_get_fullscreen(
		struct polluxdesk_server *server) {
	struct polluxdesk_toplevel *toplevel;
	wl_list_for_each(toplevel, &server->toplevels, link) {
		if (toplevel->fullscreen && !toplevel->minimized) {
			return toplevel;
		}
	}
	return NULL;
}

/* Arm the transition timer only while the login screen has not been shown yet
 * (0 = disarmed), so a settled login screen does not wake the event loop ten
 * times a second for the whole session. */
static void server_update_login_timer(struct polluxdesk_server *server) {
	if (server->login_transition_timer == NULL) {
		return;
	}
	bool waiting_for_login = server_get_login_shell(server) != NULL &&
		!server->login_shell_visible;
	wl_event_source_timer_update(server->login_transition_timer,
		waiting_for_login ? 100 : 0);
}

static void server_raise_shell_layers(struct polluxdesk_server *server);
static void xdg_toplevel_decoration_apply(struct polluxdesk_toplevel *toplevel);

static void toplevel_update_shell_flags(struct polluxdesk_toplevel *toplevel) {
	toplevel->is_desktop = toplevel_is_desktop_shell(toplevel);
	toplevel->is_dock = toplevel_is_dock_shell(toplevel);
	toplevel->is_menu_bar = toplevel_is_menu_bar(toplevel);
	toplevel->is_login_shell = toplevel_is_login_shell(toplevel);
	toplevel->is_overlay = toplevel_is_overlay(toplevel);
	toplevel->is_borderless = toplevel->is_desktop || toplevel->is_dock ||
		toplevel->is_menu_bar ||
		toplevel->is_overlay || toplevel->is_login_shell;
	/* Whether the window draws its own titlebar is negotiated through
	 * xdg-decoration and tracked by xdg_toplevel_decoration_apply(); it starts
	 * out server-side, which is also what a client that never asks for
	 * client-side decoration expects. */
	if (toplevel->is_desktop) {
		/* A session is starting under the login screen: the shell windows will
		 * paint through the transparent login page, so dim it now (see
		 * server_session_starting). */
		server_session_starting(toplevel->server);
	}
}

static void toplevel_update_shadow(struct polluxdesk_toplevel *toplevel,
		int width, int window_h, bool show_shadows) {
	int alpha = toplevel->activated
		? POLLUXDESK_SHADOW_MAX_ALPHA
		: POLLUXDESK_SHADOW_INACTIVE_ALPHA;
	wlr_scene_node_set_enabled(&toplevel->shadow->node, show_shadows);
	if (!show_shadows) {
		return;
	}
	wlr_scene_node_set_position(&toplevel->shadow->node,
		-POLLUXDESK_SHADOW_BLUR, -POLLUXDESK_SHADOW_BLUR);
	if (toplevel->shadow_width == width &&
			toplevel->shadow_height == window_h &&
			toplevel->shadow_alpha == alpha) {
		return;
	}
	struct wlr_buffer *buffer = shadow_buffer_create(width, window_h, alpha);
	if (buffer != NULL) {
		wlr_scene_buffer_set_buffer(toplevel->shadow, buffer);
		wlr_buffer_drop(buffer);
		toplevel->shadow_width = width;
		toplevel->shadow_height = window_h;
		toplevel->shadow_alpha = alpha;
	}
}

static void toplevel_update_title_text(struct polluxdesk_toplevel *toplevel,
		int width, bool show_titlebar) {
	const char *title = toplevel->xdg_toplevel->title;
	if (!show_titlebar || title == NULL || title[0] == '\0') {
		wlr_scene_node_set_enabled(&toplevel->title_text->node, false);
		return;
	}
	int max_width = width - 2 * POLLUXDESK_TITLE_TEXT_SIDE_PADDING;
	if (max_width < 1) {
		wlr_scene_node_set_enabled(&toplevel->title_text->node, false);
		return;
	}
	bool needs_render = !toplevel->title_text_valid ||
		toplevel->title_text_active != toplevel->activated ||
		toplevel->title_text_max_width != max_width ||
		toplevel->title_text_value == NULL ||
		strcmp(toplevel->title_text_value, title) != 0;
	if (needs_render) {
		struct wlr_buffer *buffer = title_text_buffer_create(title,
			toplevel->activated, max_width);
		char *value = buffer != NULL ? strdup(title) : NULL;
		if (buffer == NULL || value == NULL) {
			if (buffer != NULL) {
				wlr_buffer_drop(buffer);
			}
			wlr_scene_node_set_enabled(&toplevel->title_text->node, false);
			free(value);
			return;
		}
		toplevel->title_text_width = buffer->width;
		toplevel->title_text_height = buffer->height;
		wlr_scene_buffer_set_buffer(toplevel->title_text, buffer);
		wlr_buffer_drop(buffer);
		free(toplevel->title_text_value);
		toplevel->title_text_value = value;
		toplevel->title_text_active = toplevel->activated;
		toplevel->title_text_max_width = max_width;
		toplevel->title_text_valid = true;
	}
	/* macOS centers the window title over the whole title bar; keep it clear of
	 * the traffic lights on very narrow windows. */
	int x = (width - toplevel->title_text_width) / 2;
	if (x < POLLUXDESK_TITLE_TEXT_LEFT_RESERVED) {
		x = POLLUXDESK_TITLE_TEXT_LEFT_RESERVED;
	}
	int y = (POLLUXDESK_TITLEBAR_HEIGHT - toplevel->title_text_height) / 2;
	wlr_scene_node_set_position(&toplevel->title_text->node, x, y);
	wlr_scene_node_set_enabled(&toplevel->title_text->node, true);
}

static void toplevel_update_button_color_state(
		struct polluxdesk_toplevel *toplevel) {
	bool hovered = toplevel->server->hovered_titlebar_toplevel == toplevel &&
		toplevel->server->hovered_titlebar_button != -1;
	int color_state = toplevel->activated || hovered ? 1 : 0;
	if (toplevel->titlebar_button_color_state == color_state) {
		return;
	}
	for (int i = 0; i < 3; ++i) {
		struct wlr_buffer *buffer =
			toplevel->titlebar_button_buffers[i][color_state];
		if (buffer != NULL) {
			wlr_scene_buffer_set_buffer(toplevel->titlebar_buttons[i], buffer);
		}
	}
	toplevel->titlebar_button_color_state = color_state;
}

static void arrange_toplevel(struct polluxdesk_toplevel *toplevel) {
	struct wlr_xdg_toplevel *xdg_toplevel = toplevel->xdg_toplevel;
	struct wlr_box geo = xdg_toplevel->base->geometry;
	int width = geo.width;
	int height = geo.height;
	if (width <= 0) {
		width = xdg_toplevel->base->surface->current.width;
	}
	if (height <= 0) {
		height = xdg_toplevel->base->surface->current.height;
	}
	/* xdg window geometry can include an invisible client-side titlebar
	 * inset above the root surface. It shifts the surface down by -geo.y, so
	 * exclude that inset from the visible client height as well. */
	if (geo.y < 0 && height > -geo.y) {
		height += geo.y;
	}
	if (width < 1) {
		width = 1;
	}
	if (height < 1) {
		height = 1;
	}

	bool has_server_titlebar = !toplevel->is_borderless &&
		!toplevel->client_side_decorated;
	struct polluxdesk_toplevel *menu_bar = server_get_menu_bar(toplevel->server);
	bool fullscreen_chrome_visible = toplevel->server->fullscreen_chrome_visible ||
		(menu_bar != NULL && menu_bar->menu_open);
	bool show_titlebar = has_server_titlebar &&
		(!toplevel->fullscreen || fullscreen_chrome_visible);
	int titlebar_height = has_server_titlebar && !toplevel->fullscreen
		? POLLUXDESK_TITLEBAR_HEIGHT : 0;
	/* The Launchpad and Spotlight are borderless because the compositor must
	 * not decorate them, but they float above the desktop just like an app
	 * window and need the same drop shadow. Keeping them in the
	 * "borderless" shadow exclusion left the overlays as flat cut-outs on the
	 * wallpaper. */
	bool show_shadows = (!toplevel->is_borderless || toplevel->is_overlay) &&
		!toplevel->minimized && !toplevel->maximized &&
		!toplevel->fullscreen && !toplevel->restore_geometry_pending;

	/* App content is usually a separate scene subtree below the server
	 * titlebar. Client-side decorated windows keep their content at y=0 but
	 * still receive the compositor's system shadow. */
	/* Some Wayland clients (including winit before it receives the server-side
	 * decoration configure) report a negative geometry.y for their invisible
	 * client-side titlebar inset. Cancel that inset so the content starts at
	 * the compositor titlebar instead of leaving a strip of wallpaper below it. */
	int geometry_inset_y = geo.y < 0 ? geo.y : 0;
	wlr_scene_node_set_position(&toplevel->content_tree->node,
		0, titlebar_height + geometry_inset_y);
	wlr_scene_node_set_enabled(&toplevel->content_background->node,
		!toplevel->is_borderless);
	wlr_scene_node_set_position(&toplevel->content_background->node,
		0, titlebar_height + geometry_inset_y);
	wlr_scene_rect_set_size(toplevel->content_background, width, height);
	wlr_scene_node_set_enabled(&toplevel->titlebar->node, show_titlebar);
	if (!show_titlebar) {
		wlr_scene_node_set_enabled(&toplevel->titlebar_line->node, false);
	}
	toplevel_update_button_color_state(toplevel);
	for (int i = 0; i < 3; ++i) {
		wlr_scene_node_set_enabled(&toplevel->titlebar_buttons[i]->node,
			show_titlebar);
		bool hovered = toplevel->server->hovered_titlebar_toplevel == toplevel &&
			toplevel->server->hovered_titlebar_button == i;
		wlr_scene_node_set_enabled(&toplevel->titlebar_button_glyphs[i]->node,
			show_titlebar && hovered);
	}
	int chrome_y = toplevel->fullscreen ? POLLUXDESK_MENU_BAR_HEIGHT : 0;
	wlr_scene_node_set_position(&toplevel->titlebar->node, 0, chrome_y);

	/* Active windows keep the current strong shadow; inactive windows use a
	 * softer version. The small CPU-generated buffer changes only on resize or
	 * activation, never during ordinary movement. */
	int window_h = titlebar_height + height;
	toplevel_update_shadow(toplevel, width, window_h, show_shadows);

	if (show_titlebar) {
		wlr_scene_rect_set_size(toplevel->titlebar, width, POLLUXDESK_TITLEBAR_HEIGHT);
		/* The separator sits on the last row of the title bar; the self-drawn
		 * dui caption draws the same #24000000 line there, so both title bar
		 * kinds end with the same pixel. */
		wlr_scene_rect_set_size(toplevel->titlebar_line, width, 1);
		wlr_scene_node_set_position(&toplevel->titlebar_line->node, 0,
			chrome_y + POLLUXDESK_TITLEBAR_HEIGHT - 1);
		wlr_scene_node_set_enabled(&toplevel->titlebar_line->node, true);
		for (int i = 0; i < 3; ++i) {
			int button_x = POLLUXDESK_TITLEBAR_INSET + i * POLLUXDESK_BUTTON_SPACING;
			int button_y = chrome_y +
				(POLLUXDESK_TITLEBAR_HEIGHT - POLLUXDESK_BUTTON_SIZE) / 2;
			wlr_scene_node_set_position(&toplevel->titlebar_buttons[i]->node,
				button_x, button_y);
			wlr_scene_node_set_position(
				&toplevel->titlebar_button_glyphs[i]->node,
				button_x, button_y);
		}
	}
	toplevel_update_title_text(toplevel, width, show_titlebar);
	if (show_titlebar && chrome_y != 0) {
		wlr_scene_node_set_position(&toplevel->title_text->node,
			toplevel->title_text->node.x,
			toplevel->title_text->node.y + chrome_y);
	}

	/* Rounded window corners: four tiny wallpaper-colored masks that cover
	 * the square slivers outside the quarter-circle outline. The mask color
	 * is sampled from the wallpaper gradient at the corner's absolute Y, so
	 * the patches are regenerated when the window moves vertically. */
	const int r = POLLUXDESK_WINDOW_RADIUS;
	bool show_corners = !toplevel->is_borderless && !toplevel->fullscreen &&
		!toplevel->restore_geometry_pending &&
		width > r * 2 && window_h > r * 2;
	int corner_abs_y = -1;
	if (show_corners) {
		corner_abs_y = toplevel->scene_tree->node.y;
	}
	for (int i = 0; i < 4; ++i) {
		wlr_scene_node_set_enabled(&toplevel->corners[i]->node, show_corners);
	}
	int corner_shadow_alpha = toplevel->maximized ? 0 :
		(toplevel->activated ? POLLUXDESK_SHADOW_MAX_ALPHA
			: POLLUXDESK_SHADOW_INACTIVE_ALPHA);
	if (show_corners && (toplevel->corner_abs_y != corner_abs_y ||
			toplevel->corner_shadow_alpha != corner_shadow_alpha)) {
		const int cx[4] = { 0, width - r, 0, width - r };
		const int cy[4] = { 0, 0, window_h - r, window_h - r };
		for (int i = 0; i < 4; ++i) {
			struct wlr_buffer *buffer = corner_mask_buffer_create(
				toplevel->server, r, i,
				toplevel->scene_tree->node.y + cy[i], corner_shadow_alpha);
			if (buffer != NULL) {
				wlr_scene_buffer_set_buffer(toplevel->corners[i], buffer);
				wlr_buffer_drop(buffer);
			}
			wlr_scene_node_set_position(&toplevel->corners[i]->node, cx[i], cy[i]);
		}
		toplevel->corner_abs_y = corner_abs_y;
		toplevel->corner_shadow_alpha = corner_shadow_alpha;
	} else if (show_corners) {
		/* Same gradient band: only reposition (e.g. after a resize). */
		const int cx[4] = { 0, width - r, 0, width - r };
		const int cy[4] = { 0, 0, window_h - r, window_h - r };
		for (int i = 0; i < 4; ++i) {
			wlr_scene_node_set_position(&toplevel->corners[i]->node, cx[i], cy[i]);
		}
	}

	/* The Launchpad overlay: keep it centered on the output and pinned
	 * above every regular app window while it exists. Re-centered on every
	 * arrange so a client-side resize does not leave it misplaced. */
	if (toplevel->is_overlay && width > 1 && window_h > 1) {
		struct wlr_box box;
		server_get_output_box(toplevel->server, &box);
		wlr_scene_node_set_position(&toplevel->scene_tree->node,
			box.x + (box.width - width) / 2,
			box.y + (box.height - window_h) / 2);
		wlr_scene_node_raise_to_top(&toplevel->scene_tree->node);
	}
}

/* Height of the compositor-drawn titlebar for this window (0 when the client
 * draws its own chrome / the window is borderless). */
static int toplevel_titlebar_height(struct polluxdesk_toplevel *toplevel) {
	if (toplevel->is_borderless || toplevel->client_side_decorated ||
		toplevel->fullscreen) {
		return 0;
	}
	return POLLUXDESK_TITLEBAR_HEIGHT;
}

/* Full visible window rectangle in output coordinates, including the
 * server-drawn titlebar. Used both for resize hit-testing and for the
 * resize drag math (content size = window size minus titlebar). */
static void toplevel_visible_box(struct polluxdesk_toplevel *toplevel,
		struct wlr_box *box) {
	struct wlr_xdg_toplevel *xdg_toplevel = toplevel->xdg_toplevel;
	struct wlr_box geo = xdg_toplevel->base->geometry;
	int width = geo.width > 0 ? geo.width :
		(xdg_toplevel->base->surface->current.width > 0
			? xdg_toplevel->base->surface->current.width : 1);
	int height = geo.height > 0 ? geo.height :
		(xdg_toplevel->base->surface->current.height > 0
			? xdg_toplevel->base->surface->current.height : 1);
	if (geo.y < 0 && height > -geo.y) {
		height += geo.y;
	}
	int titlebar = toplevel_titlebar_height(toplevel);
	box->x = (int)toplevel->scene_tree->node.x;
	box->y = (int)toplevel->scene_tree->node.y;
	box->width = width;
	box->height = height + titlebar;
}

/* Returns the WLR_EDGE_* combination for a pointer over the four edges /
 * four corners of a server-decorated window, or 0 when it is not a resize
 * hotspot. Borderless/overlay/desktop windows are never resize targets. */
static uint32_t toplevel_resize_edges_at(struct polluxdesk_toplevel *toplevel,
		double lx, double ly) {
	if (toplevel->is_desktop || toplevel->is_borderless ||
			toplevel->is_overlay || toplevel->maximized ||
		toplevel->fullscreen) {
		return 0;
	}
	struct wlr_box box;
	toplevel_visible_box(toplevel, &box);
	const int in = POLLUXDESK_RESIZE_BORDER_IN;
	const int out = POLLUXDESK_RESIZE_BORDER_OUT;

	/* Every band has to be limited to the window's own extent along the other
	 * axis (plus the same small overhang, so corners stay grabbable). Without
	 * that, a left/right strip ran the full height of the output and a
	 * top/bottom strip the full width, and the resize cursor appeared far away
	 * from the window wherever one of those lines crossed the pointer. */
	bool near_x = lx >= box.x - out && lx <= box.x + box.width + out;
	bool near_y = ly >= box.y - out && ly <= box.y + box.height + out;

	bool left = near_y && lx >= box.x - out && lx < box.x + in;
	bool right = near_y && lx > box.x + box.width - in &&
		lx <= box.x + box.width + out;
	bool top = near_x && ly >= box.y - out && ly < box.y + in;
	bool bottom = near_x && ly > box.y + box.height - in &&
		ly <= box.y + box.height + out;

	uint32_t edges = 0;
	if (left) {
		edges |= WLR_EDGE_LEFT;
	}
	if (right) {
		edges |= WLR_EDGE_RIGHT;
	}
	if (top) {
		edges |= WLR_EDGE_TOP;
	}
	if (bottom) {
		edges |= WLR_EDGE_BOTTOM;
	}
	return edges;
}

static void set_resize_cursor(struct polluxdesk_server *server, uint32_t edges) {
	struct wlr_buffer *buffer = NULL;
	if (edges == (WLR_EDGE_LEFT | WLR_EDGE_TOP) ||
			edges == (WLR_EDGE_RIGHT | WLR_EDGE_BOTTOM)) {
		buffer = server->resize_cursor_nwse;
	} else if (edges == (WLR_EDGE_RIGHT | WLR_EDGE_TOP) ||
			edges == (WLR_EDGE_LEFT | WLR_EDGE_BOTTOM)) {
		buffer = server->resize_cursor_nesw;
	} else if (edges == WLR_EDGE_LEFT || edges == WLR_EDGE_RIGHT) {
		buffer = server->resize_cursor_h;
	} else if (edges == WLR_EDGE_TOP || edges == WLR_EDGE_BOTTOM) {
		buffer = server->resize_cursor_v;
	}
	if (buffer != NULL) {
		wlr_cursor_set_buffer(server->cursor, buffer, 14, 14, 1.0f);
		server->resize_cursor_shown = true;
	}
}

/* -- login <-> session transition pump ------------------------------------- */

/* Take the session windows out of the picture while the login page is on
 * screen: a new window maps on top of the scene tree, so without this the
 * session's dock appears over the login page for a frame or more while it
 * starts. Disabling the nodes is enough -- the frame pump below keeps the
 * clients painting, and their committed buffers are what the reveal shows. */
static void server_set_session_covered(struct polluxdesk_server *server,
		bool covered) {
	server->session_covered = covered;
	struct polluxdesk_toplevel *toplevel;
	wl_list_for_each(toplevel, &server->toplevels, link) {
		if (toplevel->is_login_shell) {
			continue;
		}
		wlr_scene_node_set_enabled(&toplevel->scene_tree->node,
			!covered && !toplevel->minimized);
	}
}

/* Keep the login page above everything while a transition is pending. */
static void server_transition_raise(struct polluxdesk_server *server) {
	struct polluxdesk_toplevel *login_shell = server_get_login_shell(server);
	if (login_shell != NULL) {
		wlr_scene_node_raise_to_top(&login_shell->scene_tree->node);
	}
}

/* Frame-callback pump for the transition. dui paints on wl_surface.frame
 * callbacks; a surface hidden behind the wallpaper (logout, boot) or taken out
 * of the picture (login) gets none, because wlroots only sends them for what it
 * renders. Ask the clients for frames directly so the hidden side paints its
 * real page while the user still sees the old, unchanged screen. */
static int transition_timer_cb(void *data) {
	struct polluxdesk_server *server = data;
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	struct polluxdesk_toplevel *toplevel;
	wl_list_for_each(toplevel, &server->toplevels, link) {
		if (toplevel->xdg_toplevel == NULL) {
			continue;
		}
		struct wlr_surface *surface = toplevel->xdg_toplevel->base->surface;
		if (surface != NULL) {
			wlr_surface_send_frame_done(surface, &now);
		}
	}
	server_transition_raise(server);
	/* The marker is only re-evaluated on a commit otherwise, and the shell
	 * stops committing once its windows are painted -- the settle gate would
	 * never be checked. */
	server_update_desktop_ready_marker(server);
	if (server->transition_pump_active) {
		wl_event_source_timer_update(server->transition_timer, 8);
	}
	return 0;
}

static void server_transition_pump(struct polluxdesk_server *server,
		bool active) {
	if (server->transition_timer == NULL) {
		return;
	}
	server->transition_pump_active = active;
	wl_event_source_timer_update(server->transition_timer, active ? 8 : 0);
}

/* A desktop shell mapped while the login screen is up: the session that login
 * started is beginning to paint. Keep the login page exactly as it is and take
 * the session windows out of the picture while the pump paints them; when the
 * login client goes away the finished session is swapped in. */
static void server_session_starting(struct polluxdesk_server *server) {
	if (!server->login_shell_visible || server->transition_started) {
		return;
	}
	server->transition_started = true;
	clock_gettime(CLOCK_MONOTONIC, &server->session_started_at);
	server_set_session_covered(server, true);
	server_transition_raise(server);
	server_transition_pump(server, true);
}

static void xwayland_raise_focused_view(struct polluxdesk_server *server);

static struct polluxdesk_xwayland_view *server_get_xwayland_fullscreen(
		struct polluxdesk_server *server);
static void xwayland_view_arrange(struct polluxdesk_xwayland_view *view);
static bool xwayland_finish_pending_thumb(struct polluxdesk_server *server,
		unsigned long id);
static void xwayland_finish_stale_thumbnails(struct polluxdesk_server *server,
		const struct timespec *now);

static void server_raise_shell_layers(struct polluxdesk_server *server) {
	struct polluxdesk_toplevel *shell = server_get_desktop(server);
	struct polluxdesk_toplevel *dock = server_get_dock(server);
	struct polluxdesk_toplevel *menu_bar = server_get_menu_bar(server);
	struct polluxdesk_toplevel *login_shell = server_get_login_shell(server);
	struct polluxdesk_toplevel *fullscreen = server_get_fullscreen(server);
	struct polluxdesk_xwayland_view *xwayland_fullscreen =
		server_get_xwayland_fullscreen(server);
	bool fullscreen_active = fullscreen != NULL || xwayland_fullscreen != NULL;
	struct polluxdesk_toplevel *overlay = server_get_overlay(server);
	bool desktop_session_active = shell != NULL;
	bool was_login_visible = server->login_shell_visible;
	struct polluxdesk_toplevel *toplevel;
	if (login_shell != NULL) {
		/* The login screen is fullscreen and opaque, and it is up both while the
		 * desktop shell is still starting (login) and while it is shutting down
		 * (logout). Show it as soon as it has painted its first frame -- even
		 * while a desktop is still mapped, so it covers the session that is
		 * shutting down instead of leaving a bare wallpaper gap. Do not take the
		 * chrome down before that: the desktop stays visible until the login
		 * really has something on screen. */
		/* The login page is up (boot, or logout) or has just been replaced by a
		 * session (login). It is only ever swapped in once it has painted its
		 * real page and settled: dui's first frame is the bare window background
		 * and the top bar follows the card. */
		bool login_painted = toplevel_has_buffer(login_shell) &&
			toplevel_first_buffer_age(login_shell) >
				POLLUXDESK_LOGIN_SETTLE_SECONDS;
		if (!server->login_shell_visible) {
			if (login_painted) {
				/* Swap the login page in over whatever is on screen: hide the
				 * closing session (logout) and drop the cover in the same
				 * commit, so the change is a single hard cut. */
				struct polluxdesk_toplevel *other;
				wl_list_for_each(other, &server->toplevels, link) {
					if (other == login_shell || other->is_login_shell) {
						continue;
					}
					wlr_scene_node_set_enabled(&other->scene_tree->node,
						false);
				}
				wl_list_for_each(toplevel, &server->toplevels, link) {
					if (toplevel->is_login_shell) {
						wlr_scene_node_set_enabled(
							&toplevel->scene_tree->node,
							toplevel == login_shell);
					}
				}
				server_set_session_covered(server, false);
				server_transition_pump(server, false);
				server->transition_started = false;
				wlr_scene_node_raise_to_top(&login_shell->scene_tree->node);
				server->login_shell_visible = true;
				login_ready_marker_set(true);
				server_force_full_damage(server);
				wlr_log(WLR_INFO, "login screen shown");
			} else {
				/* Still painting: keep it out of view and ask it for frames.
				 * The desktop (logout) or the wallpaper (boot) does not change
				 * at all in the meantime. */
				wlr_scene_node_lower_to_bottom(
					&login_shell->scene_tree->node);
				server_transition_pump(server, true);
			}
			server_update_login_timer(server);
			return;
		}
		wl_list_for_each(toplevel, &server->toplevels, link) {
			if (toplevel->is_login_shell) {
				wlr_scene_node_set_enabled(&toplevel->scene_tree->node,
					toplevel == login_shell);
			}
		}
		wlr_scene_node_raise_to_top(&login_shell->scene_tree->node);
		server_transition_raise(server);
		server_update_login_timer(server);
		return;
	}
	server->login_shell_visible = false;
	login_ready_marker_set(false);
	if (server->session_covered) {
		server_set_session_covered(server, false);
	}
	server->transition_started = false;
	server_transition_pump(server, false);
	wl_list_for_each(toplevel, &server->toplevels, link) {
		if (toplevel->is_login_shell) {
			wlr_scene_node_set_enabled(&toplevel->scene_tree->node, false);
		} else if (!toplevel->minimized) {
			/* The login takeover disables the session while the login screen
			 * is on top (logout). Re-enable it when the login goes away: a
			 * window that mapped during the takeover would otherwise stay
			 * disabled -- visible nowhere, and not even painted -- for the
			 * rest of the session. */
			wlr_scene_node_set_enabled(&toplevel->scene_tree->node, true);
		}
	}
	if (dock != NULL) {
		wlr_scene_node_set_enabled(&dock->scene_tree->node,
			desktop_session_active && !fullscreen_active);
	}
	if (menu_bar != NULL) {
		bool visible = desktop_session_active &&
			(!fullscreen_active || server->fullscreen_chrome_visible ||
			 menu_bar->menu_open);
		wlr_scene_node_set_enabled(&menu_bar->scene_tree->node, visible);
	}
	if (shell != NULL && shell->menu_open) {
		wlr_scene_node_raise_to_top(&shell->scene_tree->node);
	} else {
		/* Keep ordinary applications above the opaque desktop shell. */
		struct polluxdesk_toplevel *toplevel;
		wl_list_for_each_reverse(toplevel, &server->toplevels, link) {
			if (toplevel->is_desktop || toplevel->is_dock || toplevel->is_overlay ||
				toplevel->is_menu_bar || toplevel->is_borderless ||
				toplevel->fullscreen || toplevel->minimized) {
				continue;
			}
			wlr_scene_node_raise_to_top(&toplevel->scene_tree->node);
		}
	}
	if (!(shell != NULL && shell->menu_open)) {
		xwayland_raise_focused_view(server);
	}
	if (dock != NULL) {
		if (!fullscreen_active) {
			wlr_scene_node_raise_to_top(&dock->scene_tree->node);
		}
	}
	if (fullscreen != NULL) {
		wlr_scene_node_raise_to_top(&fullscreen->scene_tree->node);
	}
	if (menu_bar != NULL && (!fullscreen_active ||
			server->fullscreen_chrome_visible || menu_bar->menu_open)) {
		wlr_scene_node_raise_to_top(&menu_bar->scene_tree->node);
	}
	if (overlay != NULL) {
		wlr_scene_node_raise_to_top(&overlay->scene_tree->node);
	}
	if (server->window_menu_open && server->window_menu_tree != NULL) {
		wlr_scene_node_raise_to_top(&server->window_menu_tree->node);
	}
	if (server->spot_fix_tree != NULL) {
		wlr_scene_node_raise_to_top(&server->spot_fix_tree->node);
	}
	if (was_login_visible) {
		server_force_full_damage(server);
	}
	server_update_login_timer(server);
}

/* Re-check the login/splash transitions even when no client commits: both
 * decisions have wall-clock fallbacks (the login's paint grace, the splash's
 * 2s cap), and an idle client sends nothing for them to run on. */
static int login_transition_timer_cb(void *data) {
	struct polluxdesk_server *server = data;
	/* While the login screen is hidden behind the wallpaper it is occluded,
	 * and wlroots stops sending it frame callbacks. dui only paints when it
	 * gets one, so without this nudge the client would never compose its real
	 * login page -- the screen would keep the bare wallpaper (or fall back to
	 * the bare background frame) until the timeout. */
	server_raise_shell_layers(server);
	server_update_desktop_ready_marker(server);
	return 0;
}

static void server_update_fullscreen_chrome(struct polluxdesk_server *server) {
	struct polluxdesk_toplevel *fullscreen = server_get_fullscreen(server);
	struct polluxdesk_xwayland_view *xwayland_fullscreen =
		server_get_xwayland_fullscreen(server);
	if (fullscreen == NULL && xwayland_fullscreen == NULL) {
		if (server->fullscreen_chrome_visible) {
			server->fullscreen_chrome_visible = false;
			server_raise_shell_layers(server);
		}
		return;
	}
	struct wlr_box output_box;
	server_get_output_box(server, &output_box);
	bool visible = server->fullscreen_chrome_visible;
	if (server->cursor->y <= output_box.y + POLLUXDESK_FULLSCREEN_REVEAL_HEIGHT) {
		visible = true;
	} else if (server->cursor->y > output_box.y + POLLUXDESK_FULLSCREEN_HIDE_HEIGHT) {
		visible = false;
	}
	if (visible == server->fullscreen_chrome_visible) {
		return;
	}
	server->fullscreen_chrome_visible = visible;
	if (fullscreen != NULL) {
		arrange_toplevel(fullscreen);
	}
	if (xwayland_fullscreen != NULL) {
		xwayland_view_arrange(xwayland_fullscreen);
	}
	server_raise_shell_layers(server);
}

/* Menus are part of the desktop surface, so they share its always-on-top
 * layer with the dock. */
static void server_update_desktop_menu_layer(struct polluxdesk_server *server,
		struct polluxdesk_toplevel *desktop, bool open) {
	if (desktop == NULL || !desktop->is_desktop ||
			desktop->menu_open == open) {
		return;
	}
	desktop->menu_open = open;
	server_raise_shell_layers(server);
}

/* ---------------------------------------------------------------------------
 * Window state, published for the desktop shell.
 *
 * The shell's only way of talking to the compositor is its window title, and
 * that channel runs one way. "Which programs are running, and which of their
 * windows are minimized" is the other direction, so the compositor writes it
 * to a file instead and the shell picks it up on the one-second timer it
 * already runs. No signal, no new protocol, and a hand-edited file is just
 * as valid as anything written here.
 *
 * Written atomically: the shell reads on a timer and must never catch half a
 * record.
 *
 * Each record carries app_id, title, the minimized and focused flags, the
 * window size and the client's process id. The pid is the only usable
 * identity: dui hard-codes app_id, and the title changes with the document.
 * ------------------------------------------------------------------------ */

/* '|' separates the fields and '\n' ends the record, so a title containing
 * either would forge fields for whoever parses the file. */
static void state_sanitize(const char *src, char *dst, size_t size) {
	size_t i = 0;
	for (; src != NULL && src[i] != '\0' && i + 1 < size; ++i) {
		char c = src[i];
		dst[i] = (c == '|' || c == '\n' || c == '\r') ? ' ' : c;
	}
	dst[i] = '\0';
}

static void xwayland_write_window_state(FILE *file,
		struct polluxdesk_server *server, struct wlr_surface *focused);

static void write_window_state(struct polluxdesk_server *server) {
	const char *home = getenv("HOME");
	if (home == NULL) {
		return;
	}
	char dir[1024];
	char path[1088];
	char tmp[1120];
	snprintf(dir, sizeof(dir), "%s/.config/polluxdesk", home);
	mkdir(dir, 0755);   /* already existing is the normal case */
	snprintf(path, sizeof(path), "%s/state.conf", dir);
	snprintf(tmp, sizeof(tmp), "%s.tmp", path);

	FILE *file = fopen(tmp, "w");
	if (file == NULL) {
		return;
	}

	server->state_generation++;
	fprintf(file, "gen=%u\n", server->state_generation);
	fprintf(file, "desktop_pid=%ld\n", (long)getpid());

	struct wlr_surface *focused = server->seat != NULL
		? server->seat->keyboard_state.focused_surface : NULL;

	struct polluxdesk_toplevel *toplevel;
	wl_list_for_each(toplevel, &server->toplevels, link) {
		/* The desktop shell, the launchpad and the login screen are not
		 * applications: they must never collect a running indicator or a
		 * window thumbnail. The login screen is listed while a session starts
		 * under it, and the dock's icon for it vanishing right after the swap
		 * is a visible reflow on the dock. */
		if (toplevel->is_desktop || toplevel->is_dock ||
			toplevel->is_menu_bar || toplevel->is_overlay ||
			toplevel->is_login_shell) {
			continue;
		}
		char app_id[256];
		char title[512];
		state_sanitize(toplevel->xdg_toplevel->app_id, app_id, sizeof(app_id));
		state_sanitize(toplevel->xdg_toplevel->title, title, sizeof(title));

		/* dui hard-codes its app_id to one value for every window, so the
		 * app_id cannot say which program a window belongs to. The client's
		 * process id can: the reader resolves it to an executable name. */
		pid_t pid = 0;
		uid_t uid = 0;
		gid_t gid = 0;
		struct wl_resource *resource =
			toplevel->xdg_toplevel->base->surface->resource;
		if (resource != NULL) {
			struct wl_client *client = wl_resource_get_client(resource);
			if (client != NULL) {
				wl_client_get_credentials(client, &pid, &uid, &gid);
			}
		}

		if (toplevel->pending_thumb) {
			/* Where the shell should point grim. The window is still on
			 * screen at this moment, which is the whole point. */
			struct wlr_box box;
			toplevel_visible_box(toplevel, &box);
			fprintf(file, "thumb=%lu|%d|%d|%d|%d\n",
				(unsigned long)toplevel,
				box.x, box.y, box.width, box.height);
		}
		fprintf(file, "win=%lu|%s|%s|%d|%d|%d|%d|%ld\n",
			(unsigned long)toplevel,
			app_id,
			title,
			toplevel->minimized ? 1 : 0,
			toplevel->xdg_toplevel->base->surface == focused ? 1 : 0,
			toplevel->xdg_toplevel->base->geometry.width,
			toplevel->xdg_toplevel->base->geometry.height,
			(long)pid);
	}

	xwayland_write_window_state(file, server, focused);

	fflush(file);
	fsync(fileno(file));
	fclose(file);
	rename(tmp, path);
}

static void toggle_fullscreen(struct polluxdesk_toplevel *toplevel) {
	if (toplevel == NULL || toplevel->is_borderless || toplevel->is_dock ||
			toplevel->is_menu_bar || toplevel->is_overlay) {
		return;
	}
	struct polluxdesk_server *server = toplevel->server;
	if (!toplevel->fullscreen) {
		toplevel->fullscreen_restore_maximized = toplevel->maximized;
		toplevel->fullscreen_restore_geo.x = toplevel->scene_tree->node.x;
		toplevel->fullscreen_restore_geo.y = toplevel->scene_tree->node.y;
		toplevel->fullscreen_restore_geo.width =
			toplevel->xdg_toplevel->base->geometry.width;
		toplevel->fullscreen_restore_geo.height =
			toplevel->xdg_toplevel->base->geometry.height;
		toplevel->fullscreen = true;
		toplevel->maximized = false;
		server->fullscreen_chrome_visible = false;
		struct wlr_box output_box;
		server_get_output_box(server, &output_box);
		wlr_scene_node_set_position(&toplevel->scene_tree->node,
			output_box.x, output_box.y);
		wlr_xdg_toplevel_set_fullscreen(toplevel->xdg_toplevel, true);
		wlr_xdg_toplevel_set_size(toplevel->xdg_toplevel,
			output_box.width, output_box.height);
	} else {
		toplevel->fullscreen = false;
		wlr_xdg_toplevel_set_fullscreen(toplevel->xdg_toplevel, false);
		if (toplevel->fullscreen_restore_maximized) {
			struct wlr_box workarea_box;
			server_get_workarea_box(server, &workarea_box);
			wlr_scene_node_set_position(&toplevel->scene_tree->node,
				workarea_box.x, workarea_box.y);
			wlr_xdg_toplevel_set_size(toplevel->xdg_toplevel,
				workarea_box.width,
				workarea_box.height - POLLUXDESK_TITLEBAR_HEIGHT);
			toplevel->maximized = true;
		} else {
			wlr_scene_node_set_position(&toplevel->scene_tree->node,
				toplevel->fullscreen_restore_geo.x,
				toplevel->fullscreen_restore_geo.y);
			wlr_xdg_toplevel_set_size(toplevel->xdg_toplevel,
				toplevel->fullscreen_restore_geo.width,
				toplevel->fullscreen_restore_geo.height);
		}
	}
	arrange_toplevel(toplevel);
	server_raise_shell_layers(server);
	write_window_state(server);
}

static void toggle_maximize(struct polluxdesk_toplevel *toplevel) {
	if (toplevel->is_desktop || toplevel->is_dock) {
		return;
	}
	if (toplevel->fullscreen) {
		toggle_fullscreen(toplevel);
		return;
	}
	struct polluxdesk_server *server = toplevel->server;
	if (!toplevel->maximized) {
		toplevel->restore_geo.x = toplevel->scene_tree->node.x;
		toplevel->restore_geo.y = toplevel->scene_tree->node.y;
		toplevel->restore_geo.width = toplevel->xdg_toplevel->base->geometry.width;
		toplevel->restore_geo.height = toplevel->xdg_toplevel->base->geometry.height;

		struct wlr_box output_box;
		server_get_workarea_box(server, &output_box);
		wlr_scene_node_set_position(&toplevel->scene_tree->node,
			output_box.x, output_box.y);
		wlr_xdg_toplevel_set_size(toplevel->xdg_toplevel,
			output_box.width, output_box.height - POLLUXDESK_TITLEBAR_HEIGHT);
		wlr_xdg_toplevel_set_maximized(toplevel->xdg_toplevel, true);
		toplevel->maximized = true;
		toplevel->restore_geometry_pending = false;
	} else {
		wlr_scene_node_set_position(&toplevel->scene_tree->node,
			toplevel->restore_geo.x, toplevel->restore_geo.y);
		wlr_xdg_toplevel_set_size(toplevel->xdg_toplevel,
			toplevel->restore_geo.width, toplevel->restore_geo.height);
		wlr_xdg_toplevel_set_maximized(toplevel->xdg_toplevel, false);
		toplevel->maximized = false;
		toplevel->restore_geometry_pending = true;
	}
	arrange_toplevel(toplevel);
	server_raise_shell_layers(server);
	write_window_state(server);
}

static void restore_maximized_under_pointer(
		struct polluxdesk_toplevel *toplevel, double cursor_x, double cursor_y) {
	struct polluxdesk_server *server = toplevel->server;
	struct wlr_box maximized_box, output_box, workarea_box;
	toplevel_visible_box(toplevel, &maximized_box);
	server_get_output_box(server, &output_box);
	server_get_workarea_box(server, &workarea_box);
	double fraction = maximized_box.width > 0
		? (cursor_x - maximized_box.x) / maximized_box.width : 0.5;
	if (fraction < 0.0) { fraction = 0.0; }
	if (fraction > 1.0) { fraction = 1.0; }
	double titlebar_offset = cursor_y - maximized_box.y;
	if (titlebar_offset < 0.0) { titlebar_offset = 0.0; }
	if (titlebar_offset > POLLUXDESK_TITLEBAR_HEIGHT) {
		titlebar_offset = POLLUXDESK_TITLEBAR_HEIGHT;
	}
	int restore_width = toplevel->restore_geo.width > 0
		? toplevel->restore_geo.width : maximized_box.width;
	toggle_maximize(toplevel);

	/* Restore the pre-maximized window beneath the pointer, preserving where
	 * along the titlebar it was grabbed rather than jumping to its old screen
	 * coordinates. */
	double restore_x = cursor_x - fraction * restore_width;
	int max_x = output_box.x + output_box.width - restore_width;
	if (max_x < output_box.x) { max_x = output_box.x; }
	if (restore_x < output_box.x) { restore_x = output_box.x; }
	if (restore_x > max_x) { restore_x = max_x; }
	double restore_y = cursor_y - titlebar_offset;
	if (restore_y < workarea_box.y) { restore_y = workarea_box.y; }
	wlr_scene_node_set_position(&toplevel->scene_tree->node,
		(int)restore_x, (int)restore_y);
	arrange_toplevel(toplevel);
	server_raise_shell_layers(server);
}

static void minimize_toplevel(struct polluxdesk_toplevel *toplevel) {
	if (toplevel->is_desktop || toplevel->minimized) {
		return;
	}
	toplevel->minimized = true;
	/* The window stays on screen for one exchange. Its thumbnail has to come
	 * from somewhere: handing the shell a texture would need a protocol
	 * neither side has, and rendering the window offscreen here would mean
	 * reading pixels back off the GPU -- a much bigger job for the same
	 * picture. So the shell grabs the window's rectangle out of the
	 * composited output with grim and says when it has it, and only then is
	 * the window hidden. */
	toplevel->pending_thumb = true;
	clock_gettime(CLOCK_MONOTONIC, &toplevel->thumb_since);
	wlr_xdg_toplevel_set_activated(toplevel->xdg_toplevel, false);
	toplevel->activated = false;
	arrange_toplevel(toplevel);
	server_raise_shell_layers(toplevel->server);
	write_window_state(toplevel->server);
}

/* Hide a minimized window whose thumbnail has been taken. */
static void toplevel_finish_thumb(struct polluxdesk_toplevel *toplevel) {
	toplevel->pending_thumb = false;
	wlr_scene_node_set_enabled(&toplevel->scene_tree->node, false);
}

static void finish_pending_thumb(struct polluxdesk_server *server,
		unsigned long id) {
	struct polluxdesk_toplevel *toplevel;
	wl_list_for_each(toplevel, &server->toplevels, link) {
		if ((unsigned long)toplevel != id || !toplevel->pending_thumb) {
			continue;
		}
		toplevel_finish_thumb(toplevel);
		write_window_state(server);
		return;
	}
	if (xwayland_finish_pending_thumb(server, id)) {
		write_window_state(server);
	}
}

static void update_background(struct polluxdesk_output *output) {
	struct wlr_scene_tree *tree = output->background_tree;
	int width = output->wlr_output->width;
	int height = output->wlr_output->height;
	if (width <= 0 || height <= 0) {
		return;
	}
	if (width == output->background_width && height == output->background_height) {
		return;
	}
	output->background_width = width;
	output->background_height = height;
	int stripe_height = height / POLLUXDESK_BACKGROUND_STRIPES;
	for (int i = 0; i < POLLUXDESK_BACKGROUND_STRIPES; ++i) {
		float t = (float)i / (float)(POLLUXDESK_BACKGROUND_STRIPES - 1);
		float color[4] = {
			gBackgroundTop[0] + (gBackgroundBottom[0] - gBackgroundTop[0]) * t,
			gBackgroundTop[1] + (gBackgroundBottom[1] - gBackgroundTop[1]) * t,
			gBackgroundTop[2] + (gBackgroundBottom[2] - gBackgroundTop[2]) * t,
			1.0f,
		};
		if (output->background_stripes[i] == NULL) {
			output->background_stripes[i] = wlr_scene_rect_create(tree, 0, 0, color);
		} else {
			wlr_scene_rect_set_color(output->background_stripes[i], color);
		}
		int stripe_h = (i == POLLUXDESK_BACKGROUND_STRIPES - 1)
			? height - stripe_height * i : stripe_height;
		wlr_scene_rect_set_size(output->background_stripes[i], width, stripe_h);
		wlr_scene_node_set_position(&output->background_stripes[i]->node,
			0, stripe_height * i);
	}
	wlr_scene_node_lower_to_bottom(&tree->node);
}

/* Force the next commit to redraw the whole output. Disabling the session's scene
 * subtrees when the login page takes over does not damage every pixel they
 * covered, so the old dock/menu bar could survive in the frame that carries the
 * swap (visible as a one-frame dock residue). Re-applying the wallpaper stripe
 * colours damages the full output; the colours are unchanged, so nothing moves. */
static void server_force_full_damage(struct polluxdesk_server *server) {
	struct polluxdesk_output *output;
	wl_list_for_each(output, &server->outputs, link) {
		if (output->wlr_output->height <= 0) {
			continue;
		}
		/* Toggle the wallpaper tree as well: a scene-tree enable change damages
		 * the subtree it covers, which is the whole output. */
		if (output->background_tree != NULL) {
			wlr_scene_node_set_enabled(&output->background_tree->node, false);
			wlr_scene_node_set_enabled(&output->background_tree->node, true);
		}
		for (int i = 0; i < POLLUXDESK_BACKGROUND_STRIPES; ++i) {
			struct wlr_scene_rect *stripe = output->background_stripes[i];
			if (stripe == NULL) {
				continue;
			}
			float t = (float)i / (float)(POLLUXDESK_BACKGROUND_STRIPES - 1);
			float color[4] = {
				gBackgroundTop[0] + (gBackgroundBottom[0] - gBackgroundTop[0]) * t,
				gBackgroundTop[1] + (gBackgroundBottom[1] - gBackgroundTop[1]) * t,
				gBackgroundTop[2] + (gBackgroundBottom[2] - gBackgroundTop[2]) * t,
				1.0f,
			};
			/* Set a slightly different colour first: wlr_scene_rect_set_color()
			 * may skip identical colours, and the damage is what we want. */
			float nudged[4] = { color[0] + 0.002f, color[1], color[2], 1.0f };
			wlr_scene_rect_set_color(stripe, nudged);
			wlr_scene_rect_set_color(stripe, color);
		}
	}
}

static void begin_interactive(struct polluxdesk_toplevel *toplevel,
		enum polluxdesk_cursor_mode mode, uint32_t edges);

static void focus_toplevel(struct polluxdesk_toplevel *toplevel);

/* Put the menu's owner on the left or right half of the output. macOS calls
 * these "Move Window to Left/Right Side of Screen"; the title bar stays on top
 * and the client gets the remaining content height. */
static void tile_toplevel(struct polluxdesk_toplevel *toplevel, bool right) {
	if (toplevel == NULL || toplevel->is_borderless ||
			toplevel->is_overlay || toplevel->is_desktop ||
			toplevel->is_dock || toplevel->is_menu_bar) {
		return;
	}
	/* Use the work area, not the raw output: a tiled window must start below
	 * the menu bar (its title bar would otherwise be hidden under it) and end
	 * above the dock. */
	struct wlr_box output;
	server_get_workarea_box(toplevel->server, &output);
	const int titlebar = toplevel_titlebar_height(toplevel);
	const int width = output.width / 2;
	const int content_height = output.height - titlebar;
	if (width <= 0 || content_height <= 0) {
		return;
	}
	if (toplevel->fullscreen) {
		toplevel->fullscreen = false;
		wlr_xdg_toplevel_set_fullscreen(toplevel->xdg_toplevel, false);
	}
	if (toplevel->maximized) {
		toplevel->maximized = false;
		wlr_xdg_toplevel_set_maximized(toplevel->xdg_toplevel, false);
	}
	toplevel->restore_geometry_pending = false;
	wlr_xdg_toplevel_set_size(toplevel->xdg_toplevel,
		(uint32_t)width, (uint32_t)content_height);
	wlr_scene_node_set_position(&toplevel->scene_tree->node,
		output.x + (right ? width : 0), output.y);
	focus_toplevel(toplevel);
	write_window_state(toplevel->server);
}

/* Right-click on a title bar. Returns true when the menu was opened (and the
 * click must not reach the client). */
static bool window_menu_open_at(struct polluxdesk_server *server,
		struct polluxdesk_toplevel *toplevel, double lx, double ly) {
	if (toplevel == NULL || toplevel->is_borderless ||
			toplevel->is_overlay || toplevel->is_desktop ||
			toplevel->is_dock || toplevel->is_menu_bar) {
		return false;
	}
	struct wlr_box box;
	toplevel_visible_box(toplevel, &box);
	const int titlebar = toplevel_titlebar_height(toplevel);
	if (titlebar <= 0 || lx < box.x || lx >= box.x + box.width ||
			ly < box.y || ly >= box.y + titlebar) {
		return false;
	}
	struct wlr_box output;
	server_get_output_box(server, &output);
	int x = (int)lx - 24;
	if (x + POLLUXDESK_MENU_WIDTH > output.x + output.width - 8) {
		x = output.x + output.width - POLLUXDESK_MENU_WIDTH - 8;
	}
	if (x < output.x + 8) {
		x = output.x + 8;
	}
	int y = box.y + titlebar + 2;
	if (y + POLLUXDESK_MENU_HEIGHT > output.y + output.height - 8) {
		y = box.y - POLLUXDESK_MENU_HEIGHT - 2;
	}
	if (y < output.y + 2) {
		y = output.y + 2;
	}
	focus_toplevel(toplevel);
	window_menu_show(server, toplevel, x, y);
	return true;
}

static void window_menu_activate(struct polluxdesk_server *server, int item) {
	struct polluxdesk_toplevel *owner = server->window_menu_owner;
	window_menu_close(server);
	if (owner == NULL) {
		return;
	}
	switch (item) {
	case 0:
		minimize_toplevel(owner);
		break;
	case 1:
		toggle_maximize(owner);
		break;
	case 2:
		toggle_fullscreen(owner);
		break;
	case 3:
		tile_toplevel(owner, false);
		break;
	case 4:
		tile_toplevel(owner, true);
		break;
	case 5:
		wlr_xdg_toplevel_send_close(owner->xdg_toplevel);
		break;
	default:
		break;
	}
}

static void xwayland_view_deactivate_surface(struct wlr_surface *surface);

static void focus_toplevel(struct polluxdesk_toplevel *toplevel) {
	/* Note: this function only deals with keyboard focus. */
	if (toplevel == NULL || toplevel->is_desktop || toplevel->is_dock ||
		toplevel->is_menu_bar) {
		/* The desktop wallpaper shell never takes keyboard focus; the
		 * borderless login shell does. */
		return;
	}
	if (toplevel->minimized) {
		toplevel->minimized = false;
		/* Restored before the shell got round to the grab: the window is
		 * wanted back, so there is nothing left to hide. */
		toplevel->pending_thumb = false;
		wlr_scene_node_set_enabled(&toplevel->scene_tree->node, true);
	}
	struct polluxdesk_server *server = toplevel->server;
	if (server->window_menu_open && server->window_menu_owner != toplevel) {
		window_menu_close(server);
	}
	struct wlr_seat *seat = server->seat;
	struct wlr_surface *prev_surface = seat->keyboard_state.focused_surface;
	struct wlr_surface *surface = toplevel->xdg_toplevel->base->surface;

	/* Launchpad overlay dismissal: focusing ANY other toplevel (clicking
	 * another window, Alt-Tab, ...) closes the overlay. */
	if (toplevel != NULL && !toplevel->is_overlay) {
		struct polluxdesk_toplevel *overlay = server_get_overlay(server);
		if (overlay != NULL && overlay != toplevel) {
			wlr_xdg_toplevel_send_close(overlay->xdg_toplevel);
		}
	}

	if (prev_surface == surface) {
		/* Don't re-focus an already focused surface. Restoring a minimized
		 * window lands here, so the state still has to be published. */
		toplevel->activated = true;
		arrange_toplevel(toplevel);
		server_raise_shell_layers(server);
		write_window_state(server);
		return;
	}
	if (prev_surface) {
		/*
		 * Deactivate the previously focused surface. This lets the client know
		 * it no longer has focus and the client will repaint accordingly, e.g.
		 * stop displaying a caret.
		 */
		struct wlr_xdg_toplevel *prev_toplevel =
			wlr_xdg_toplevel_try_from_wlr_surface(prev_surface);
		if (prev_toplevel != NULL) {
			wlr_xdg_toplevel_set_activated(prev_toplevel, false);
			if (prev_toplevel->base != NULL && prev_toplevel->base->data != NULL) {
				struct wlr_scene_tree *tree = prev_toplevel->base->data;
				struct polluxdesk_toplevel *previous = tree->node.data;
				if (previous != NULL) {
					previous->activated = false;
					arrange_toplevel(previous);
				}
			}
		}
	}
	if (prev_surface != NULL &&
			wlr_xdg_toplevel_try_from_wlr_surface(prev_surface) == NULL) {
		xwayland_view_deactivate_surface(prev_surface);
	}
	struct wlr_keyboard *keyboard = wlr_seat_get_keyboard(seat);
	/* Move the toplevel to the front */
	wlr_scene_node_raise_to_top(&toplevel->scene_tree->node);
	wl_list_remove(&toplevel->link);
	wl_list_insert(&server->toplevels, &toplevel->link);
	/* Activate the new surface */
	wlr_xdg_toplevel_set_activated(toplevel->xdg_toplevel, true);
	toplevel->activated = true;
	arrange_toplevel(toplevel);
	/*
	 * Tell the seat to have the keyboard enter this surface. wlroots will keep
	 * track of this and automatically send key events to the appropriate
	 * clients without additional work on your part.
	 */
	if (keyboard != NULL) {
		wlr_seat_keyboard_notify_enter(seat, surface,
			keyboard->keycodes, keyboard->num_keycodes, &keyboard->modifiers);
	}
	ime_sync_focus(server);
	server_raise_shell_layers(server);
	write_window_state(server);
}

/* Bring back a window the shell asked for by id, which is the pointer value
 * published in state.conf. The shell has no protocol of its own to call, so
 * the request arrives as a window title; see xdg_toplevel_set_title. */
static bool xwayland_restore_minimized(struct polluxdesk_server *server,
		unsigned long id);

static void restore_minimized(struct polluxdesk_server *server,
		unsigned long id) {
	struct polluxdesk_toplevel *toplevel;
	wl_list_for_each(toplevel, &server->toplevels, link) {
		if ((unsigned long)toplevel != id) {
			continue;
		}
		/* focus_toplevel() clears the minimized flag, re-enables the scene
		 * node and raises the window, which is exactly a restore. */
		focus_toplevel(toplevel);
		return;
	}
	xwayland_restore_minimized(server, id);
}

static void keyboard_handle_modifiers(
		struct wl_listener *listener, void *data) {
	/* This event is raised when a modifier key, such as shift or alt, is
	 * pressed. We simply communicate this to the client. */
	struct polluxdesk_keyboard *keyboard =
		wl_container_of(listener, keyboard, modifiers);
	/*
	 * A seat can only have one keyboard, but this is a limitation of the
	 * Wayland protocol - not wlroots. We assign all connected keyboards to the
	 * same seat. You can swap out the underlying wlr_keyboard like this and
	 * wlr_seat handles this transparently.
	 */
	wlr_seat_set_keyboard(keyboard->server->seat, keyboard->wlr_keyboard);
	/* Send modifiers to the client. */
	wlr_seat_keyboard_notify_modifiers(keyboard->server->seat,
		&keyboard->wlr_keyboard->modifiers);
}

struct polluxdesk_xwayland_view;
static void xwayland_view_toggle_fullscreen(struct polluxdesk_xwayland_view *view);
static void xwayland_view_toggle_maximize(struct polluxdesk_xwayland_view *view);

static bool handle_keybinding(struct polluxdesk_server *server, xkb_keysym_t sym) {
	/*
	 * Here we handle compositor keybindings. This is when the compositor is
	 * processing keys, rather than passing them on to the client for its own
	 * processing.
	 *
	 * This function assumes Alt is held down.
	 */
	switch (sym) {
	case XKB_KEY_Escape:
		wl_display_terminate(server->wl_display);
		break;
	case XKB_KEY_Tab:
		/* Cycle to the next toplevel; minimized windows are restored. */
		if (wl_list_length(&server->toplevels) < 2) {
			break;
		}
		struct polluxdesk_toplevel *next_toplevel =
			wl_container_of(server->toplevels.prev, next_toplevel, link);
		focus_toplevel(next_toplevel);
		break;
	case XKB_KEY_F11: {
		struct wlr_surface *surface = server->seat != NULL
			? server->seat->keyboard_state.focused_surface : NULL;
		struct wlr_xdg_toplevel *xdg_toplevel = surface != NULL
			? wlr_xdg_toplevel_try_from_wlr_surface(surface) : NULL;
		if (xdg_toplevel != NULL && xdg_toplevel->base->data != NULL) {
			struct wlr_scene_tree *tree = xdg_toplevel->base->data;
			struct polluxdesk_toplevel *toplevel = tree->node.data;
			toggle_fullscreen(toplevel);
		} else if (surface != NULL) {
			struct wlr_xwayland_surface *xsurface =
				wlr_xwayland_surface_try_from_wlr_surface(surface);
			if (xsurface != NULL && xsurface->data != NULL) {
				xwayland_view_toggle_fullscreen(xsurface->data);
			}
		}
		break;
	}
	case XKB_KEY_F10: {
		struct wlr_surface *surface = server->seat != NULL
			? server->seat->keyboard_state.focused_surface : NULL;
		struct wlr_xdg_toplevel *xdg_toplevel = surface != NULL
			? wlr_xdg_toplevel_try_from_wlr_surface(surface) : NULL;
		if (xdg_toplevel != NULL && xdg_toplevel->base->data != NULL) {
			struct wlr_scene_tree *tree = xdg_toplevel->base->data;
			toggle_maximize(tree->node.data);
		} else if (surface != NULL) {
			struct wlr_xwayland_surface *xsurface =
				wlr_xwayland_surface_try_from_wlr_surface(surface);
			if (xsurface != NULL && xsurface->data != NULL) {
				xwayland_view_toggle_maximize(xsurface->data);
			}
		}
		break;
	}
	case XKB_KEY_space:
		/* Alt+Space is this desktop's Cmd+Space: open/close Spotlight. */
		spawn_spotlight(server);
		break;
	default:
		return false;
	}
	return true;
}

static void keyboard_handle_key(
		struct wl_listener *listener, void *data) {
	/* This event is raised when a key is pressed or released. */
	struct polluxdesk_keyboard *keyboard =
		wl_container_of(listener, keyboard, key);
	struct polluxdesk_server *server = keyboard->server;
	struct wlr_keyboard_key_event *event = data;
	struct wlr_seat *seat = server->seat;

	power_note_activity(server);

	/* Translate libinput keycode -> xkbcommon */
	uint32_t keycode = event->keycode + 8;
	/* Get a list of keysyms based on the keymap for this keyboard */
	const xkb_keysym_t *syms;
	int nsyms = xkb_state_key_get_syms(
			keyboard->wlr_keyboard->xkb_state, keycode, &syms);

	bool handled = false;
	uint32_t modifiers = wlr_keyboard_get_modifiers(keyboard->wlr_keyboard);
	if (event->state == WL_KEYBOARD_KEY_STATE_PRESSED) {
		/* If alt is held down and this button was _pressed_, we attempt to
		 * process it as a compositor keybinding. F11 toggles fullscreen on its
		 * own as well, matching the usual desktop shortcut. */
		for (int i = 0; i < nsyms; i++) {
			if ((modifiers & WLR_MODIFIER_ALT) || syms[i] == XKB_KEY_F11) {
				handled = handle_keybinding(server, syms[i]);
			}
		}
	}

	if (!handled && event->state == WL_KEYBOARD_KEY_STATE_PRESSED &&
			server->window_menu_open) {
		for (int i = 0; i < nsyms; i++) {
			if (syms[i] == XKB_KEY_Escape) {
				window_menu_close(server);
				handled = true;
				break;
			}
		}
	}

	/* Overlay dismissal: Escape closes the Launchpad or Spotlight whether or
	 * not the keyboard focus happened to land on it (a keyboard that arrived
	 * after the overlay mapped is exactly the case where it did not). No Alt
	 * is needed. */
	if (!handled && event->state == WL_KEYBOARD_KEY_STATE_PRESSED) {
		for (int i = 0; i < nsyms; i++) {
			if (syms[i] != XKB_KEY_Escape) {
				continue;
			}
			struct polluxdesk_toplevel *overlay = server_get_overlay(server);
			if (overlay != NULL) {
				wlr_xdg_toplevel_send_close(overlay->xdg_toplevel);
				handled = true;
			}
			break;
		}
	}

	/* The input method only claims keys when a client text field has focus and
	 * the desktop's input source is 拼音; otherwise every key goes straight
	 * through, exactly as before. */
	if (!handled) {
		handled = ime_handle_key(server, keyboard, event, keycode, syms,
			nsyms);
	}
	/* A key the IME swallowed must not leak its release to the client either
	 * (a lone key-up moves some apps' caret handling on). */
	if (!handled && event->state == WL_KEYBOARD_KEY_STATE_RELEASED &&
			server->ime_target != NULL && server->ime_buffer_len > 0 &&
			nsyms > 0 && syms[0] >= XKB_KEY_a && syms[0] <= XKB_KEY_z) {
		handled = true;
	}

	if (!handled) {
		/* Otherwise, we pass it along to the client. */
		wlr_seat_set_keyboard(seat, keyboard->wlr_keyboard);
		wlr_seat_keyboard_notify_key(seat, event->time_msec,
			event->keycode, event->state);
	}
}

/* The seat's capabilities are what the clients are told about; they have to
 * be recomputed when a keyboard goes away as well as when one arrives. */
static void update_seat_capabilities(struct polluxdesk_server *server) {
	uint32_t caps = WL_SEAT_CAPABILITY_POINTER;
	/* In the headless verification mode there is no physical keyboard, and
	 * wlrctl's virtual one only exists for the instant a command runs. Advertise
	 * the keyboard from the start so clients create their wl_keyboard before the
	 * input arrives; a device with no keyboard would otherwise leave every
	 * client deaf to it. */
	if (!wl_list_empty(&server->keyboards) ||
			getenv("POLLUX_VIRTUAL_INPUT") != NULL) {
		caps |= WL_SEAT_CAPABILITY_KEYBOARD;
	}
	if (server->has_touch_device) {
		caps |= WL_SEAT_CAPABILITY_TOUCH;
	}
	wlr_seat_set_capabilities(server->seat, caps);
}

static void keyboard_handle_destroy(struct wl_listener *listener, void *data) {
	/* This event is raised by the keyboard base wlr_input_device to signal
	 * the destruction of the wlr_keyboard. It will no longer receive events
	 * and should be destroyed.
	 */
	struct polluxdesk_keyboard *keyboard =
		wl_container_of(listener, keyboard, destroy);
	wl_list_remove(&keyboard->modifiers.link);
	wl_list_remove(&keyboard->key.link);
	wl_list_remove(&keyboard->destroy.link);
	wl_list_remove(&keyboard->link);

	/* wlroots clears the seat's keyboard when the keyboard it points at is
	 * destroyed, and nothing here used to put another one back.  That left
	 * the seat with no keyboard at all -- after which focus_toplevel()
	 * stopped sending the keyboard-enter, and every window on the desktop
	 * became unable to receive a single keystroke.  It is reachable by
	 * unplugging a USB keyboard, and it is exactly what happens when the
	 * wlrctl test hook's virtual keyboard disconnects.
	 *
	 * The focused client has to be told about the replacement: as far as it
	 * knows its keyboard vanished with the old one. */
	struct polluxdesk_server *server = keyboard->server;
	struct wlr_seat *seat = server->seat;
	struct wlr_surface *focused = seat != NULL
		? seat->keyboard_state.focused_surface : NULL;

	if (!wl_list_empty(&server->keyboards)) {
		struct polluxdesk_keyboard *next =
			wl_container_of(server->keyboards.next, next, link);
		wlr_seat_set_keyboard(seat, next->wlr_keyboard);
		if (focused != NULL) {
			wlr_seat_keyboard_notify_enter(seat, focused,
				next->wlr_keyboard->keycodes,
				next->wlr_keyboard->num_keycodes,
				&next->wlr_keyboard->modifiers);
		}
	}
	update_seat_capabilities(server);

	free(keyboard);
}

static void server_new_keyboard(struct polluxdesk_server *server,
		struct wlr_input_device *device) {
	struct wlr_keyboard *wlr_keyboard = wlr_keyboard_from_input_device(device);

	struct polluxdesk_keyboard *keyboard = calloc(1, sizeof(*keyboard));
	keyboard->server = server;
	keyboard->wlr_keyboard = wlr_keyboard;

	/* A real keyboard arrives without a keymap and needs one; this assumes
	 * the defaults (e.g. layout = "us").  A *virtual* keyboard arrives with
	 * the keymap its client sent, and that keymap is what its keycodes mean:
	 * overwriting it translates every key through the wrong layout, so the
	 * typed text comes out as something else entirely.  Only fill in what is
	 * missing. */
	if (wlr_keyboard->keymap == NULL) {
		struct xkb_context *context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
		struct xkb_keymap *keymap = xkb_keymap_new_from_names(context, NULL,
			XKB_KEYMAP_COMPILE_NO_FLAGS);

		wlr_keyboard_set_keymap(wlr_keyboard, keymap);
		xkb_keymap_unref(keymap);
		xkb_context_unref(context);
	}
	wlr_keyboard_set_repeat_info(wlr_keyboard, 25, 600);

	/* Here we set up listeners for keyboard events. */
	keyboard->modifiers.notify = keyboard_handle_modifiers;
	wl_signal_add(&wlr_keyboard->events.modifiers, &keyboard->modifiers);
	keyboard->key.notify = keyboard_handle_key;
	wl_signal_add(&wlr_keyboard->events.key, &keyboard->key);
	keyboard->destroy.notify = keyboard_handle_destroy;
	wl_signal_add(&device->events.destroy, &keyboard->destroy);

	wlr_seat_set_keyboard(server->seat, keyboard->wlr_keyboard);

	/* And add the keyboard to our list of keyboards */
	wl_list_insert(&server->keyboards, &keyboard->link);

	/* A keyboard can arrive after the focused window was mapped (a USB
	 * keyboard, or wlrctl/wtype's short-lived virtual one). focus_toplevel()
	 * could not send a keyboard-enter event when the window mapped because the
	 * seat had no keyboard at all, so the window would never receive a single
	 * key. Give the keyboard to the window that is actually active now -- an
	 * overlay first, then the last activated window -- rather than trusting
	 * the stale focused surface, and wlroots sends this keyboard's keymap
	 * along with the enter event. */
	struct polluxdesk_toplevel *target = server_get_overlay(server);
	if (target == NULL) {
		struct polluxdesk_toplevel *candidate;
		wl_list_for_each(candidate, &server->toplevels, link) {
			if (candidate->activated && !candidate->minimized &&
					!candidate->is_desktop && !candidate->is_dock &&
					!candidate->is_menu_bar) {
				target = candidate;
				break;
			}
		}
	}
	if (target != NULL) {
		struct wlr_surface *surface = target->xdg_toplevel->base->surface;
		if (server->seat->keyboard_state.focused_surface == surface) {
			wlr_seat_keyboard_notify_enter(server->seat, surface,
				keyboard->wlr_keyboard->keycodes,
				keyboard->wlr_keyboard->num_keycodes,
				&keyboard->wlr_keyboard->modifiers);
		} else {
			focus_toplevel(target);
		}
	}
}

static void server_new_pointer(struct polluxdesk_server *server,
		struct wlr_input_device *device) {
	/* Pointer handling is proxied through wlr_cursor, but the touchpad needs
	 * one thing configured that nothing else can do for it.
	 *
	 * This laptop's clickpad (an ELAN I2C touchpad, reported through hmt and
	 * evdev) has no separate buttons: the whole pad is the button.  Tapping
	 * it lightly is a gesture that has to be recognised in software, and
	 * libinput leaves that recognition off until someone asks for it -- so
	 * the pad only reacted to a press hard enough to click.  wlroots proxies
	 * every pointer and configures nothing itself, which is why enabling it
	 * is the compositor's job.  The tap API lives on libinput's own device
	 * object, reachable from here through the libinput backend.
	 *
	 * A device with no tap support -- a mouse, a trackpoint -- reports zero
	 * fingers and is left exactly as it was. */
	if (!wlr_input_device_is_libinput(device)) {
		/* Nested backend pointers and virtual pointers are not libinput
		 * devices; asking for the libinput handle would abort inside
		 * wlroots (assert on the device impl). Just attach them. */
		wlr_cursor_attach_input_device(server->cursor, device);
		return;
	}
	struct libinput_device *libinput_device = wlr_libinput_get_device_handle(device);
	if (libinput_device == NULL) {
		wlr_cursor_attach_input_device(server->cursor, device);
		return;
	}

	const int fingers = libinput_device_config_tap_get_finger_count(libinput_device);
	if (fingers > 0) {
		if (libinput_device_config_tap_set_enabled(libinput_device,
				LIBINPUT_CONFIG_TAP_ENABLED) == LIBINPUT_CONFIG_STATUS_SUCCESS) {
			/* Tap-and-drag comes with tapping: a tap followed by a finger
			 * held down drags, which is what everyone expects a tap to do
			 * once it works at all. */
			if (libinput_device_config_tap_set_drag_enabled(libinput_device,
					LIBINPUT_CONFIG_DRAG_ENABLED) != LIBINPUT_CONFIG_STATUS_SUCCESS) {
				wlr_log(WLR_INFO, "tap and drag not supported on %s", device->name);
			}
			wlr_log(WLR_INFO, "tap to click enabled on %s (%d fingers)",
				device->name, fingers);
		} else {
			wlr_log(WLR_ERROR, "could not enable tap to click on %s", device->name);
		}
	} else {
		wlr_log(WLR_INFO, "pointer %s: no tap support", device->name);
	}

	wlr_cursor_attach_input_device(server->cursor, device);
}

static void server_new_virtual_pointer(struct wl_listener *listener,
		void *data) {
	/* Test hook companion to POLLUX_VIRTUAL_INPUT.  A virtual pointer arrives
	 * as an input device that nobody has attached to the cursor yet, so
	 * without this its motion and button events are delivered to the
	 * protocol and then dropped: wlrctl would report success while the
	 * cursor never moves.  Attaching it makes the injected events follow the
	 * same path as a real mouse. */
	struct polluxdesk_server *server =
		wl_container_of(listener, server, new_virtual_pointer);
	struct wlr_virtual_pointer_v1_new_pointer_event *event = data;
	wlr_cursor_attach_input_device(server->cursor,
		&event->new_pointer->pointer.base);
	/* A headless backend has no real input, so without this the seat keeps
	 * advertising zero capabilities and clients never create a wl_pointer
	 * at all -- wlrctl would move a cursor that no client can see. */
	update_seat_capabilities(server);
}

static void server_new_virtual_keyboard(struct wl_listener *listener,
		void *data) {
	/* Test hook companion to POLLUX_VIRTUAL_INPUT.  wlrctl can drive the
	 * cursor without this, but not the keyboard, and a text field cannot be
	 * verified by clicking alone.  A virtual keyboard arrives as an input
	 * device like any other, so it goes through the same setup a real one
	 * does: xkb keymap, key handling, and a place in the seat. */
	struct polluxdesk_server *server =
		wl_container_of(listener, server, new_virtual_keyboard);
	struct wlr_virtual_keyboard_v1 *virtual_keyboard = data;
	server_new_keyboard(server, &virtual_keyboard->keyboard.base);
	/* Same reason as for the virtual pointer: the headless seat has no real
	 * keyboard, so the new one has to be announced in the capabilities. */
	update_seat_capabilities(server);
}

static void server_new_input(struct wl_listener *listener, void *data) {
	/* This event is raised by the backend when a new input device becomes
	 * available. */
	struct polluxdesk_server *server =
		wl_container_of(listener, server, new_input);
	struct wlr_input_device *device = data;
	switch (device->type) {
	case WLR_INPUT_DEVICE_KEYBOARD:
		server_new_keyboard(server, device);
		break;
	case WLR_INPUT_DEVICE_POINTER:
		server_new_pointer(server, device);
		break;
	case WLR_INPUT_DEVICE_TOUCH:
		server->has_touch_device = true;
		wlr_cursor_attach_input_device(server->cursor, device);
		break;
	default:
		break;
	}
	/* We need to let the wlr_seat know what our capabilities are, which is
	 * communiciated to the client. In TinyWL we always have a cursor, even if
	 * there are no pointer devices, so we always include that capability. */
	update_seat_capabilities(server);
}

static bool take_requested_cursor_rotation(int *angle) {
	FILE *file = fopen("/tmp/polluxdesk-cursor-angle", "r");
	if (file == NULL) {
		return false;
	}
	int value = 0;
	bool ok = fscanf(file, "%d", &value) == 1;
	fclose(file);
	remove("/tmp/polluxdesk-cursor-angle");
	if (!ok) {
		return false;
	}
	*angle = value;
	return true;
}

static bool server_try_set_rotated_client_cursor(
		struct polluxdesk_server *server, struct wlr_surface *surface,
		int32_t hotspot_x, int32_t hotspot_y, int angle_degrees) {
	int width = surface->current.width;
	int height = surface->current.height;
	struct wlr_buffer *source = surface->current.buffer;
	wlr_log(WLR_INFO, "cursor rotation try: %dx%d hotspot %d,%d angle %d buffer=%p",
		width, height, hotspot_x, hotspot_y, angle_degrees, (void *)source);
	if (source == NULL || width < 1 || height < 1 ||
			width > 512 || height > 512) {
		wlr_log(WLR_INFO, "cursor rotation skipped: invalid source/dimensions");
		return false;
	}
	double radians = (double)angle_degrees * 3.14159265358979323846 / 180.0;
	double c = cos(radians);
	double s = sin(radians);
	int new_width = (int)ceil(fabs(width * c) + fabs(height * s));
	int new_height = (int)ceil(fabs(width * s) + fabs(height * c));
	if (new_width < 1 || new_height < 1 ||
			new_width > 1024 || new_height > 1024) {
		return false;
	}
	void *data = NULL;
	uint32_t format = 0;
	size_t stride = 0;
	if (!wlr_buffer_begin_data_ptr_access(source,
			WLR_BUFFER_DATA_PTR_ACCESS_READ, &data, &format, &stride)) {
		wlr_log(WLR_INFO, "cursor rotation skipped: data_ptr_access failed");
		return false;
	}
	if (format != DRM_FORMAT_ARGB8888 && format != DRM_FORMAT_XRGB8888) {
		wlr_log(WLR_INFO, "cursor rotation skipped: unsupported format 0x%x", format);
		wlr_buffer_end_data_ptr_access(source);
		return false;
	}
	wlr_log(WLR_INFO, "cursor rotation source: format=0x%x stride=%zu", format, stride);
	FILE *cursor_dump = fopen("/tmp/polluxdesk-cursor-source.raw", "wb");
	if (cursor_dump != NULL) {
		fprintf(cursor_dump, "%d %d %d %d %u %zu\n",
			width, height, hotspot_x, hotspot_y, format, stride);
		for (int row = 0; row < height; ++row) {
			fwrite((const uint8_t *)data + (size_t)row * stride, 4,
				(size_t)width, cursor_dump);
		}
		fclose(cursor_dump);
	}
	struct polluxdesk_shadow_buffer *rotated =
		calloc(1, sizeof(*rotated));
	if (rotated == NULL) {
		wlr_log(WLR_INFO, "cursor rotation skipped: calloc failed");
		wlr_buffer_end_data_ptr_access(source);
		return false;
	}
	rotated->pixels = calloc((size_t)new_width * new_height, sizeof(uint32_t));
	if (rotated->pixels == NULL) {
		wlr_log(WLR_INFO, "cursor rotation skipped: pixel calloc failed");
		free(rotated);
		wlr_buffer_end_data_ptr_access(source);
		return false;
	}
	wlr_buffer_init(&rotated->base, &shadow_buffer_impl,
		new_width, new_height);
	double cx = width / 2.0;
	double cy = height / 2.0;
	double ncx = new_width / 2.0;
	double ncy = new_height / 2.0;
	for (int y = 0; y < new_height; ++y) {
		for (int x = 0; x < new_width; ++x) {
			double dx = x + 0.5 - ncx;
			double dy = y + 0.5 - ncy;
			double sx = cx + dx * c + dy * s;
			double sy = cy - dx * s + dy * c;
			int ix = (int)floor(sx);
			int iy = (int)floor(sy);
			if (ix < 0 || ix >= width || iy < 0 || iy >= height) {
				continue;
			}
			uint32_t pixel = 0;
			memcpy(&pixel, (const uint8_t *)data +
				(size_t)iy * stride + (size_t)ix * 4, 4);
			if (format == DRM_FORMAT_XRGB8888) {
				pixel |= 0xFF000000u;
			}
			rotated->pixels[y * new_width + x] = pixel;
		}
	}
	wlr_buffer_end_data_ptr_access(source);
	long new_hx = lround(ncx + (hotspot_x - cx) * c -
		(hotspot_y - cy) * s);
	long new_hy = lround(ncy + (hotspot_x - cx) * s +
		(hotspot_y - cy) * c);
	if (new_hx < 0) new_hx = 0;
	if (new_hx >= new_width) new_hx = new_width - 1;
	if (new_hy < 0) new_hy = 0;
	if (new_hy >= new_height) new_hy = new_height - 1;
	wlr_cursor_set_buffer(server->cursor, &rotated->base,
		(int32_t)new_hx, (int32_t)new_hy, 1.0f);
	wlr_buffer_drop(&rotated->base);
	wlr_log(WLR_INFO, "rotated cursor surface %dx%d hotspot %d,%d by %d deg -> %dx%d hotspot %ld,%ld",
		width, height, hotspot_x, hotspot_y, angle_degrees,
		new_width, new_height, new_hx, new_hy);
	return true;
}

struct cursor_rotation_pending {
	struct wl_listener commit;
	struct wl_listener destroy;
	struct polluxdesk_server *server;
	struct wlr_surface *surface;
	int angle;
	int32_t hotspot_x, hotspot_y;
};
static struct cursor_rotation_pending *g_cursor_rotation_pending;

static void cursor_rotation_discard_pending(void) {
	if (g_cursor_rotation_pending == NULL) {
		return;
	}
	wl_list_remove(&g_cursor_rotation_pending->commit.link);
	wl_list_remove(&g_cursor_rotation_pending->destroy.link);
	free(g_cursor_rotation_pending);
	g_cursor_rotation_pending = NULL;
}

static void cursor_rotation_on_commit(struct wl_listener *listener,
		void *data) {
	(void)data;
	struct cursor_rotation_pending *pending =
		wl_container_of(listener, pending, commit);
	if (pending->surface->current.buffer == NULL) {
		return;
	}
	if (!server_try_set_rotated_client_cursor(pending->server,
			pending->surface, pending->hotspot_x, pending->hotspot_y,
			pending->angle)) {
		wlr_log(WLR_INFO, "cursor rotation after commit failed; keeping normal cursor");
	}
	cursor_rotation_discard_pending();
}

static void cursor_rotation_on_destroy(struct wl_listener *listener,
		void *data) {
	(void)data;
	struct cursor_rotation_pending *pending =
		wl_container_of(listener, pending, destroy);
	cursor_rotation_discard_pending();
}

static void cursor_rotation_schedule(struct polluxdesk_server *server,
		struct wlr_surface *surface, int32_t hotspot_x, int32_t hotspot_y,
		int angle) {
	cursor_rotation_discard_pending();
	struct cursor_rotation_pending *pending = calloc(1, sizeof(*pending));
	if (pending == NULL) {
		return;
	}
	pending->server = server;
	pending->surface = surface;
	pending->angle = angle;
	pending->hotspot_x = hotspot_x;
	pending->hotspot_y = hotspot_y;
	pending->commit.notify = cursor_rotation_on_commit;
	pending->destroy.notify = cursor_rotation_on_destroy;
	wl_signal_add(&surface->events.commit, &pending->commit);
	wl_signal_add(&surface->events.destroy, &pending->destroy);
	g_cursor_rotation_pending = pending;
}

static void seat_request_cursor(struct wl_listener *listener, void *data) {
	struct polluxdesk_server *server = wl_container_of(
			listener, server, request_cursor);
	/* This event is raised by the seat when a client provides a cursor image */
	struct wlr_seat_pointer_request_set_cursor_event *event = data;
	struct wlr_seat_client *focused_client =
		server->seat->pointer_state.focused_client;
	/* This can be sent by any client, so we check to make sure this one is
	 * actually has pointer focus first. */
	if (focused_client == event->seat_client) {
		/* Once we've vetted the client, we can tell the cursor to use the
		 * provided surface as the cursor image. It will set the hardware cursor
		 * on the output that it's currently on and continue to do so as the
		 * cursor moves between outputs. */
		int rotate_angle = 0;
		if (event->surface != NULL &&
				take_requested_cursor_rotation(&rotate_angle)) {
			/* Chromium often calls set_cursor before committing the cursor
			 * surface's first buffer.  In that case install the normal surface
			 * now and rotate it as soon as its buffer is committed. */
			if (!server_try_set_rotated_client_cursor(server, event->surface,
					event->hotspot_x, event->hotspot_y, rotate_angle)) {
				wlr_cursor_set_surface(server->cursor, event->surface,
						event->hotspot_x, event->hotspot_y);
				cursor_rotation_schedule(server, event->surface,
						event->hotspot_x, event->hotspot_y, rotate_angle);
			}
		} else {
			wlr_cursor_set_surface(server->cursor, event->surface,
					event->hotspot_x, event->hotspot_y);
		}
	}
}

static void seat_pointer_focus_change(struct wl_listener *listener, void *data) {
	struct polluxdesk_server *server = wl_container_of(
			listener, server, pointer_focus_change);
	/* This event is raised when the pointer focus is changed, including when the
	 * client is closed. We set the cursor image to its default if target surface
	 * is NULL */
	struct wlr_seat_pointer_focus_change_event *event = data;
	/* Keep a visible default cursor whenever focus changes; clients can
	 * replace it afterwards via request_set_cursor. */
	wlr_cursor_set_xcursor(server->cursor, server->cursor_mgr, "default");
}

static void seat_request_set_selection(struct wl_listener *listener, void *data) {
	/* This event is raised by the seat when a client wants to set the selection,
	 * usually when the user copies something. wlroots allows compositors to
	 * ignore such requests if they so choose, but in polluxdesk we always honor
	 */
	struct polluxdesk_server *server = wl_container_of(
			listener, server, request_set_selection);
	struct wlr_seat_request_set_selection_event *event = data;
	wlr_seat_set_selection(server->seat, event->source, event->serial);
}

static void seat_request_set_primary_selection(struct wl_listener *listener,
		void *data) {
	/* Same deal for the PRIMARY selection, the one Unix text selection
	 * and middle-click paste use. Without a handler here the request is
	 * dropped and every middle-click paste (wayst, GTK, Qt, ...) does
	 * nothing, because the compositor never owns a primary selection. */
	struct polluxdesk_server *server = wl_container_of(
			listener, server, request_set_primary_selection);
	struct wlr_seat_request_set_primary_selection_event *event = data;
	wlr_seat_set_primary_selection(server->seat, event->source, event->serial);
}

static struct polluxdesk_toplevel *scene_node_get_toplevel(struct wlr_scene_node *node) {
	/* Window chrome nodes and the window tree itself all carry the toplevel
	 * pointer in node.data; popups / background stripes don't. */
	while (node != NULL && node->data == NULL) {
		if (node->parent == NULL) {
			return NULL;
		}
		node = &node->parent->node;
	}
	return node != NULL ? node->data : NULL;
}

static bool desktop_shell_consumes_input(struct polluxdesk_server *server,
		struct polluxdesk_toplevel *desktop, double lx, double ly) {
	(void)lx;
	if (desktop->menu_open) {
		return true;
	}
	struct wlr_box box;
	server_get_output_box(server, &box);
	return ly < box.y + POLLUXDESK_SHELL_BAR_HIT_HEIGHT ||
		ly >= box.y + box.height - POLLUXDESK_DOCK_WORKAREA_HEIGHT;
}

static bool dock_shell_consumes_input(struct polluxdesk_server *server,
		struct polluxdesk_toplevel *dock, double lx, double ly) {
	if (dock->menu_open) {
		return true;
	}
	if (dock->dock_hit_box_valid) {
		const struct wlr_box *hit = &dock->dock_hit_box;
		if (lx < hit->x || lx >= hit->x + hit->width ||
				ly < hit->y || ly >= hit->y + hit->height) {
			return false;
		}
		int radius = dock->dock_hit_radius;
		if (radius > hit->width / 2) { radius = hit->width / 2; }
		if (radius > hit->height / 2) { radius = hit->height / 2; }
		if (radius <= 0) {
			return true;
		}
		double nearest_x = fmin(fmax(lx, hit->x + radius),
			hit->x + hit->width - radius);
		double nearest_y = fmin(fmax(ly, hit->y + radius),
			hit->y + hit->height - radius);
		double dx = lx - nearest_x;
		double dy = ly - nearest_y;
		return dx * dx + dy * dy <= (double)radius * radius;
	}
	struct wlr_box box;
	server_get_output_box(server, &box);
	return ly >= box.y + box.height - POLLUXDESK_DOCK_WORKAREA_HEIGHT;
}

static struct wlr_scene_node *scene_node_at_toplevel(
		struct polluxdesk_toplevel *toplevel, double lx, double ly,
		double *sx, double *sy) {
	struct wlr_scene_node *node = wlr_scene_node_at(
		&toplevel->scene_tree->node, lx, ly, sx, sy);
	if (node == &toplevel->shadow->node) {
		return NULL;
	}
	for (int i = 0; i < 4; ++i) {
		if (node == &toplevel->corners[i]->node) {
			return NULL;
		}
	}
	return node;
}

static uint32_t toplevel_resize_edges_at(struct polluxdesk_toplevel *toplevel,
		double lx, double ly);

static struct wlr_scene_node *xwayland_scene_node_at(
		struct polluxdesk_server *server, double lx, double ly,
		double *sx, double *sy);
static bool xwayland_surface_is_focused(struct polluxdesk_server *server);

static struct polluxdesk_toplevel *desktop_toplevel_at(
		struct polluxdesk_server *server, double lx, double ly,
		struct wlr_surface **surface, double *sx, double *sy,
		struct wlr_scene_node **result_node) {
	/* The dock toplevel is full-screen for transparent positioning, but only
	 * its bottom work-area band consumes input; elsewhere hit-test through it. */
	if (surface != NULL) {
		*surface = NULL;
	}
	struct wlr_scene_node *node = wlr_scene_node_at(
		&server->scene->tree.node, lx, ly, sx, sy);
	struct polluxdesk_toplevel *toplevel = scene_node_get_toplevel(node);
	bool passthrough = toplevel != NULL &&
		((toplevel->is_desktop &&
			!desktop_shell_consumes_input(server, toplevel, lx, ly)) ||
		 (toplevel->is_dock &&
			!dock_shell_consumes_input(server, toplevel, lx, ly)));
	if (passthrough) {
		struct polluxdesk_toplevel *passthrough_shell = toplevel;
		struct polluxdesk_toplevel *candidate;
		wl_list_for_each(candidate, &server->toplevels, link) {
			if (candidate->is_borderless || candidate->minimized) {
				continue;
			}
			struct wlr_scene_node *app_node = scene_node_at_toplevel(
				candidate, lx, ly, sx, sy);
			/* The rounded-corner masks are visual-only and are skipped above,
			 * but those exact corner pixels still belong to the resize frame. */
			if (app_node != NULL ||
				toplevel_resize_edges_at(candidate, lx, ly) != 0) {
				node = app_node;
				toplevel = candidate;
				break;
			}
		}
		/* XWayland views are not in server->toplevels (that list is
		 * polluxdesk_toplevel only), so the xdg passthrough above cannot
		 * find them.  The desktop wallpaper is always the topmost scene
		 * node, so without this the click still resolves to the desktop
		 * and the XWayland view can never be focused again. */
		if (toplevel == passthrough_shell ||
				xwayland_surface_is_focused(server)) {
			struct wlr_scene_node *xw_node =
				xwayland_scene_node_at(server, lx, ly, sx, sy);
			if (xw_node != NULL) {
				node = xw_node;
				toplevel = NULL;
			}
		}
		/* Outside the visible dock and any application, pass events to the
		 * desktop instead of swallowing them in the dock's fullscreen surface. */
		if (passthrough_shell->is_dock && toplevel == passthrough_shell) {
			struct polluxdesk_toplevel *desktop = server_get_desktop(server);
			if (desktop != NULL) {
				node = wlr_scene_node_at(&desktop->scene_tree->node,
					lx, ly, sx, sy);
				toplevel = desktop;
			}
		}
	}
	if (result_node != NULL) {
		*result_node = node;
	}
	if (node != NULL && node->type == WLR_SCENE_NODE_BUFFER) {
		struct wlr_scene_buffer *scene_buffer = wlr_scene_buffer_from_node(node);
		struct wlr_scene_surface *scene_surface =
			wlr_scene_surface_try_from_buffer(scene_buffer);
		if (scene_surface != NULL) {
			if (surface != NULL) {
				*surface = scene_surface->surface;
			}
		}
	}
	return toplevel;
}

static int titlebar_button_at(struct polluxdesk_toplevel *toplevel,
		struct wlr_scene_node *node) {
	if (node == NULL ||
		(node->type != WLR_SCENE_NODE_RECT &&
		 node->type != WLR_SCENE_NODE_BUFFER)) {
		return -1;
	}
	for (int i = 0; i < 3; ++i) {
		if (node == &toplevel->titlebar_buttons[i]->node ||
			node == &toplevel->titlebar_button_glyphs[i]->node) {
			return i;
		}
	}
	return -1;
}

static bool titlebar_button_group_at(struct polluxdesk_toplevel *toplevel,
		double lx, double ly) {
	if (toplevel->is_borderless || toplevel->client_side_decorated) {
		return false;
	}
	struct polluxdesk_toplevel *menu_bar =
		server_get_menu_bar(toplevel->server);
	bool fullscreen_chrome_visible =
		toplevel->server->fullscreen_chrome_visible ||
		(menu_bar != NULL && menu_bar->menu_open);
	if (toplevel->fullscreen && !fullscreen_chrome_visible) {
		return false;
	}
	int chrome_y = toplevel->fullscreen ? POLLUXDESK_MENU_BAR_HEIGHT : 0;
	double left = toplevel->scene_tree->node.x + POLLUXDESK_TITLEBAR_INSET;
	double top = toplevel->scene_tree->node.y + chrome_y +
		(POLLUXDESK_TITLEBAR_HEIGHT - POLLUXDESK_BUTTON_SIZE) / 2;
	double right = left + 2 * POLLUXDESK_BUTTON_SPACING +
		POLLUXDESK_BUTTON_SIZE;
	double bottom = top + POLLUXDESK_BUTTON_SIZE;
	return lx >= left && lx < right && ly >= top && ly < bottom;
}

static void server_set_titlebar_button_hover(
		struct polluxdesk_server *server,
		struct polluxdesk_toplevel *toplevel, int button) {
	if (button == -1) {
		toplevel = NULL;
	}
	if (server->hovered_titlebar_toplevel == toplevel &&
		server->hovered_titlebar_button == button) {
		return;
	}
	if (server->hovered_titlebar_toplevel != NULL &&
		server->hovered_titlebar_button >= 0) {
		wlr_scene_node_set_enabled(
			&server->hovered_titlebar_toplevel->titlebar_button_glyphs[
				server->hovered_titlebar_button]->node, false);
	}
	struct polluxdesk_toplevel *previous = server->hovered_titlebar_toplevel;
	server->hovered_titlebar_toplevel = toplevel;
	server->hovered_titlebar_button = button;
	if (previous != NULL) {
		toplevel_update_button_color_state(previous);
	}
	if (toplevel != NULL) {
		if (toplevel != previous) {
			toplevel_update_button_color_state(toplevel);
		}
		if (button >= 0) {
			wlr_scene_node_set_enabled(
				&toplevel->titlebar_button_glyphs[button]->node, true);
		}
	}
}

static void reset_cursor_mode(struct polluxdesk_server *server) {
	/* Reset the cursor mode to passthrough. */
	server->cursor_mode = POLLUXDESK_CURSOR_PASSTHROUGH;
	server->grabbed_toplevel = NULL;
	server_set_maximize_preview(server, false);
	server->maximize_restore_pending = false;
	server->drag_pending_x = server->drag_pending_y = 0.0;
	server->drag_pending_token_x = server->drag_pending_token_y = 0;
	server->drag_released_token_x = server->drag_released_token_y = 0;
	server->drag_released_sign_x = server->drag_released_sign_y = 0;
}

/* Return true only when the actual window frame reaches or crosses an edge;
 * the compositor shadow is deliberately excluded from the hit geometry. */
static bool drag_edge_is_near(double position, double delta,
		double boundary, int direction, double speed) {
	if (delta * direction <= 0.0 || speed >= POLLUXDESK_DRAG_SLOW_SPEED) {
		return false;
	}
	double before = (position - boundary) * direction;
	double after = before + delta * direction;
	/* Trigger only on the motion that reaches the frame-to-frame contact line,
	 * or while the frame is still exactly at that line. */
	return (before <= 0.0 && after >= 0.0) ||
		(before >= 0.0 && before <= 1.0);
}

static uint64_t drag_window_edge_token(struct polluxdesk_toplevel *other,
		unsigned int edge) {
	return UINT64_C(0x8000000000000000) ^
		((uint64_t)(uintptr_t)other << 3) ^ edge;
}

static void drag_record_edge(uint64_t *token, bool near_edge,
		uint64_t candidate) {
	if (*token == 0 && near_edge) {
		*token = candidate;
	}
}

static bool drag_axis_resisted(struct polluxdesk_server *server,
		double *delta, uint64_t edge_token, double speed,
		double breakaway_px, bool horizontal) {
	if (*delta == 0.0) {
		return false;
	}
	double *pending = horizontal
		? &server->drag_pending_x : &server->drag_pending_y;
	uint64_t *pending_token = horizontal
		? &server->drag_pending_token_x : &server->drag_pending_token_y;
	uint64_t *released_token = horizontal
		? &server->drag_released_token_x : &server->drag_released_token_y;
	int *released_sign = horizontal
		? &server->drag_released_sign_x : &server->drag_released_sign_y;
	int direction = *delta > 0.0 ? 1 : -1;
	if (*released_token != 0 && direction != *released_sign) {
		*released_token = 0;
		*released_sign = 0;
		*pending = 0.0;
		*pending_token = 0;
	}
	if (speed >= POLLUXDESK_DRAG_SLOW_SPEED || edge_token == 0) {
		*pending = 0.0;
		*pending_token = 0;
		if (edge_token == 0) {
			*released_token = 0;
			*released_sign = 0;
		}
		return false;
	}
	if (*released_token == edge_token) {
		return false;
	}
	if (*pending_token != edge_token) {
		*pending = 0.0;
		*pending_token = edge_token;
	}
	*pending += *delta;
	if (fabs(*pending) < breakaway_px) {
		*delta = 0.0;
		return true;
	}
	/* The cursor has overcome static friction. Discard the held distance and
	 * let only this and subsequent pointer motion move the frame, avoiding a
	 * catch-up jump. */
	*pending = 0.0;
	*pending_token = 0;
	*released_token = edge_token;
	*released_sign = direction;
	return false;
}

static void apply_window_edge_resistance(struct polluxdesk_server *server,
		struct polluxdesk_toplevel *toplevel, double *dx, double *dy,
		double speed_x, double speed_y) {
	struct wlr_box output_box, workarea_box, moving_box;
	server_get_output_box(server, &output_box);
	server_get_workarea_box(server, &workarea_box);
	toplevel_visible_box(toplevel, &moving_box);
	double x = toplevel->scene_tree->node.x;
	double y = toplevel->scene_tree->node.y;

	/* Only the visible frame is a snap edge; its compositor shadow is not part
	 * of the geometry. Keep the edge keys distinct so breaking free of the dock
	 * does not disable resistance at the physical display edge farther down. */
	uint64_t edge_x = 0, edge_y = 0;
	drag_record_edge(&edge_x,
		drag_edge_is_near(x, *dx, output_box.x, -1, speed_x),
		POLLUXDESK_EDGE_TOKEN_SCREEN_LEFT);
	drag_record_edge(&edge_x,
		drag_edge_is_near(x, *dx,
			output_box.x + output_box.width - moving_box.width, 1, speed_x),
		POLLUXDESK_EDGE_TOKEN_SCREEN_RIGHT);
	drag_record_edge(&edge_y,
		drag_edge_is_near(y, *dy, output_box.y, -1, speed_y),
		POLLUXDESK_EDGE_TOKEN_SCREEN_TOP);
	drag_record_edge(&edge_y,
		drag_edge_is_near(y, *dy,
			workarea_box.y, -1, speed_y),
		POLLUXDESK_EDGE_TOKEN_MENU_BAR);
	drag_record_edge(&edge_y,
		drag_edge_is_near(y, *dy,
			workarea_box.y + workarea_box.height - moving_box.height,
			1, speed_y), POLLUXDESK_EDGE_TOKEN_DOCK);
	drag_record_edge(&edge_y,
		drag_edge_is_near(y, *dy,
			output_box.y + output_box.height - moving_box.height,
			1, speed_y), POLLUXDESK_EDGE_TOKEN_SCREEN_BOTTOM);

	/* Window edges have the same soft resistance when slowly crossing another
	 * window. This gives side-by-side windows a subtle magnetic seam without
	 * preventing intentional overlap or fast movement. */
	struct polluxdesk_toplevel *other;
	wl_list_for_each(other, &server->toplevels, link) {
		if (other == toplevel || other->is_borderless || other->minimized) {
			continue;
		}
		struct wlr_box other_box;
		toplevel_visible_box(other, &other_box);
		bool vertical_overlap = moving_box.y < other_box.y + other_box.height &&
			moving_box.y + moving_box.height > other_box.y;
		bool horizontal_overlap = moving_box.x < other_box.x + other_box.width &&
			moving_box.x + moving_box.width > other_box.x;
		/* Only an opposing visible frame edge is a magnetic stop. Once two
		 * windows overlap, ignore the hidden far edge so a covered window's
		 * shadow/frame cannot create an early resistance point. */
		if (vertical_overlap && *dx > 0.0 &&
				moving_box.x + moving_box.width <= other_box.x) {
			drag_record_edge(&edge_x,
				drag_edge_is_near(x, *dx,
					other_box.x - moving_box.width, 1, speed_x),
				drag_window_edge_token(other, 1));
		} else if (vertical_overlap && *dx < 0.0 &&
				moving_box.x >= other_box.x + other_box.width) {
			drag_record_edge(&edge_x,
				drag_edge_is_near(x, *dx,
					other_box.x + other_box.width, -1, speed_x),
				drag_window_edge_token(other, 2));
		}
		if (horizontal_overlap && *dy > 0.0 &&
				moving_box.y + moving_box.height <= other_box.y) {
			drag_record_edge(&edge_y,
				drag_edge_is_near(y, *dy,
					other_box.y - moving_box.height, 1, speed_y),
				drag_window_edge_token(other, 5));
		} else if (horizontal_overlap && *dy < 0.0 &&
				moving_box.y >= other_box.y + other_box.height) {
			drag_record_edge(&edge_y,
				drag_edge_is_near(y, *dy,
					other_box.y + other_box.height, -1, speed_y),
				drag_window_edge_token(other, 6));
		}
	}
	struct wlr_output *primary = server_get_primary_output(server);
	double breakaway_px = POLLUXDESK_DRAG_BREAKAWAY_FALLBACK_PX;
	if (primary != NULL && primary->width > 0 && primary->phys_width > 0) {
		breakaway_px = (double)primary->width * POLLUXDESK_DRAG_BREAKAWAY_MM /
			(double)primary->phys_width;
		if (breakaway_px < 12.0) { breakaway_px = 12.0; }
		if (breakaway_px > 96.0) { breakaway_px = 96.0; }
	}
	drag_axis_resisted(server, dx, edge_x, speed_x, breakaway_px, true);
	drag_axis_resisted(server, dy, edge_y, speed_y, breakaway_px, false);
}

static void process_cursor_move(struct polluxdesk_server *server) {
	/* Integrate pointer deltas so edge resistance can be applied only to slow
	 * movement; the cursor itself remains completely unaffected. */
	struct polluxdesk_toplevel *toplevel = server->grabbed_toplevel;
	if (server->maximize_restore_pending) {
		double moved_x = server->cursor->x - server->maximize_restore_start_x;
		double moved_y = server->cursor->y - server->maximize_restore_start_y;
		if (sqrt(moved_x * moved_x + moved_y * moved_y) <
				POLLUXDESK_MAXIMIZED_DRAG_RESTORE_THRESHOLD) {
			clock_gettime(CLOCK_MONOTONIC, &server->drag_last_time);
			server->drag_last_x = server->cursor->x;
			server->drag_last_y = server->cursor->y;
			return;
		}
		server->maximize_restore_pending = false;
		restore_maximized_under_pointer(toplevel,
			server->cursor->x, server->cursor->y);
		clock_gettime(CLOCK_MONOTONIC, &server->drag_last_time);
		server->drag_last_x = server->cursor->x;
		server->drag_last_y = server->cursor->y;
		return;
	}
	struct wlr_box workarea;
	server_get_workarea_box(server, &workarea);
	bool show_maximize_preview = !toplevel->maximized && !toplevel->fullscreen &&
		server->cursor->y < workarea.y;
	server_set_maximize_preview(server, show_maximize_preview);
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	double dx = server->cursor->x - server->drag_last_x;
	double dy = server->cursor->y - server->drag_last_y;
	double elapsed = (now.tv_sec - server->drag_last_time.tv_sec) +
		(now.tv_nsec - server->drag_last_time.tv_nsec) / 1000000000.0;
	double speed = elapsed > 0.0 ? sqrt(dx * dx + dy * dy) / elapsed : 1e9;
	server->drag_last_x = server->cursor->x;
	server->drag_last_y = server->cursor->y;
	server->drag_last_time = now;
	apply_window_edge_resistance(server, toplevel, &dx, &dy,
		speed, speed);
	double next_y = toplevel->scene_tree->node.y + dy;
	if (next_y < workarea.y) {
		next_y = workarea.y;
	}
	wlr_scene_node_set_position(&toplevel->scene_tree->node,
		toplevel->scene_tree->node.x + dx, (int)next_y);
}

static void process_cursor_resize(struct polluxdesk_server *server) {
	/*
	 * Resizing the grabbed toplevel can be a little bit complicated, because we
	 * could be resizing from any corner or edge. This not only resizes the
	 * toplevel on one or two axes, but can also move the toplevel if you resize
	 * from the top or left edges (or top-left corner).
	 *
	 * Note that some shortcuts are taken here. In a more fleshed-out
	 * compositor, you'd wait for the client to prepare a buffer at the new
	 * size, then commit any movement that was prepared.
	 */
	struct polluxdesk_toplevel *toplevel = server->grabbed_toplevel;
	double border_x = server->cursor->x - server->grab_x;
	double border_y = server->cursor->y - server->grab_y;
	int new_left = server->grab_geobox.x;
	int new_right = server->grab_geobox.x + server->grab_geobox.width;
	int new_top = server->grab_geobox.y;
	int new_bottom = server->grab_geobox.y + server->grab_geobox.height;
	struct wlr_box workarea_box;
	server_get_workarea_box(server, &workarea_box);

	if (server->resize_edges & WLR_EDGE_TOP) {
		new_top = border_y;
		if (new_top < workarea_box.y) {
			new_top = workarea_box.y;
		}
		if (new_top >= new_bottom) {
			new_top = new_bottom - 1;
		}
	} else if (server->resize_edges & WLR_EDGE_BOTTOM) {
		new_bottom = border_y;
		if (new_bottom <= new_top) {
			new_bottom = new_top + 1;
		}
	}
	if (server->resize_edges & WLR_EDGE_LEFT) {
		new_left = border_x;
		if (new_left >= new_right) {
			new_left = new_right - 1;
		}
	} else if (server->resize_edges & WLR_EDGE_RIGHT) {
		new_right = border_x;
		if (new_right <= new_left) {
			new_right = new_left + 1;
		}
	}

	int titlebar = toplevel_titlebar_height(toplevel);
	int new_window_width = new_right - new_left;
	int new_window_height = new_bottom - new_top;
	int new_content_width = new_window_width;
	int new_content_height = new_window_height - titlebar;
	if (new_content_width < 1) {
		new_content_width = 1;
	}
	if (new_content_height < 1) {
		new_content_height = 1;
	}
	wlr_scene_node_set_position(&toplevel->scene_tree->node,
		new_left, new_top);
	wlr_xdg_toplevel_set_size(toplevel->xdg_toplevel,
		new_content_width, new_content_height);
}

struct polluxdesk_xwayland_view;
static struct polluxdesk_xwayland_view *xwayland_view_from_node(
		struct polluxdesk_server *server, struct wlr_scene_node *node);
static bool xwayland_view_drag_motion(struct polluxdesk_server *server);
static void xwayland_view_end_drag(struct polluxdesk_server *server);
static bool xwayland_view_handle_titlebar_press(
		struct polluxdesk_server *server, struct wlr_scene_node *node);
static void focus_xwayland_view(struct polluxdesk_xwayland_view *view);
static void xwayland_view_deactivate_surface(struct wlr_surface *surface);

static void process_cursor_motion(struct polluxdesk_server *server, uint32_t time) {
	server_update_fullscreen_chrome(server);
	if (xwayland_view_drag_motion(server)) {
		return;
	}
	/* If the mode is non-passthrough, delegate to those functions. */
	if (server->cursor_mode == POLLUXDESK_CURSOR_MOVE) {
		process_cursor_move(server);
		return;
	} else if (server->cursor_mode == POLLUXDESK_CURSOR_RESIZE) {
		process_cursor_resize(server);
		return;
	}

	/* The window menu is modal: motion only moves its highlight, it is not
	 * forwarded to the window underneath. */
	if (server->window_menu_open) {
		window_menu_update_hover(server, server->cursor->x, server->cursor->y);
		return;
	}

	/* Otherwise, find the toplevel under the pointer and send the event along. */
	double sx, sy;
	struct wlr_seat *seat = server->seat;
	struct wlr_surface *surface = NULL;
	struct wlr_scene_node *node = NULL;
	struct polluxdesk_toplevel *toplevel = desktop_toplevel_at(server,
			server->cursor->x, server->cursor->y, &surface, &sx, &sy, &node);
	int hovered_button = toplevel != NULL
		? titlebar_button_at(toplevel, node) : -1;
	if (hovered_button == -1 && toplevel != NULL &&
			titlebar_button_group_at(toplevel,
				server->cursor->x, server->cursor->y)) {
		hovered_button = -2;
	}
	server_set_titlebar_button_hover(server, toplevel, hovered_button);

	/* Server-drawn borders: show a resize cursor and keep the border events
	 * inside the compositor so clients only see content-area pointer input. */
	struct polluxdesk_toplevel *hover_toplevel = toplevel;
	uint32_t edges = hover_toplevel ?
		toplevel_resize_edges_at(hover_toplevel,
			server->cursor->x, server->cursor->y) : 0;
	if (edges != 0) {
		/* Do NOT clear pointer focus here: the focus-change listener resets
		 * the cursor to "default", which would immediately hide the resize
		 * cursor. Leaving focus untouched still lets border clicks start an
		 * interactive resize (server_cursor_button owns those presses). */
		set_resize_cursor(server, edges);
		return;
	}

	/* Off the border again: put the arrow back. Staying over the same surface
	 * means no pointer focus change, so the focus-change listener above never
	 * fires and the resize cursor would otherwise be left up -- an arrow
	 * pointing at both window edges with the pointer nowhere near either. */
	if (server->resize_cursor_shown) {
		server->resize_cursor_shown = false;
		wlr_cursor_set_xcursor(server->cursor, server->cursor_mgr, "default");
	}

	if (!toplevel) {
		/* If there's no toplevel under the cursor, set the cursor image to a
		 * default. This is what makes the cursor image appear when you move it
		 * around the screen, not over any toplevels. */
		wlr_cursor_set_xcursor(server->cursor, server->cursor_mgr, "default");
	}
	if (surface) {
		/*
		 * Send pointer enter and motion events.
		 *
		 * The enter event gives the surface "pointer focus", which is distinct
		 * from keyboard focus. You get pointer focus by moving the pointer over
		 * a window.
		 *
		 * Note that wlroots will avoid sending duplicate enter/motion events if
		 * the surface has already has pointer focus or if the client is already
		 * aware of the coordinates passed.
		 */
		wlr_seat_pointer_notify_enter(seat, surface, sx, sy);
		wlr_seat_pointer_notify_motion(seat, time, sx, sy);
	} else {
		/* Clear pointer focus so future button events and such are not sent to
		 * the last client to have the cursor over it. */
		wlr_seat_pointer_clear_focus(seat);
	}
}

static void server_cursor_motion(struct wl_listener *listener, void *data) {
	/* This event is forwarded by the cursor when a pointer emits a _relative_
	 * pointer motion event (i.e. a delta) */
	struct polluxdesk_server *server =
		wl_container_of(listener, server, cursor_motion);
	struct wlr_pointer_motion_event *event = data;
	power_note_activity(server);
	/* The cursor doesn't move unless we tell it to. The cursor automatically
	 * handles constraining the motion to the output layout, as well as any
	 * special configuration applied for the specific input device which
	 * generated the event. You can pass NULL for the device if you want to move
	 * the cursor around without any input. */
	wlr_cursor_move(server->cursor, &event->pointer->base,
			event->delta_x, event->delta_y);
	process_cursor_motion(server, event->time_msec);
}

static void server_cursor_motion_absolute(
		struct wl_listener *listener, void *data) {
	/* This event is forwarded by the cursor when a pointer emits an _absolute_
	 * motion event, from 0..1 on each axis. This happens, for example, when
	 * wlroots is running under a Wayland window rather than KMS+DRM, and you
	 * move the mouse over the window. You could enter the window from any edge,
	 * so we have to warp the mouse there. There is also some hardware which
	 * emits these events. */
	struct polluxdesk_server *server =
		wl_container_of(listener, server, cursor_motion_absolute);
	struct wlr_pointer_motion_absolute_event *event = data;
	power_note_activity(server);
	wlr_cursor_warp_absolute(server->cursor, &event->pointer->base, event->x,
		event->y);
	process_cursor_motion(server, event->time_msec);
}

static void server_cursor_touch_down(struct wl_listener *listener,
		void *data) {
	struct polluxdesk_server *server =
		wl_container_of(listener, server, cursor_touch_down);
	struct wlr_touch_down_event *event = data;

	double lx, ly;
	wlr_cursor_absolute_to_layout_coords(server->cursor,
		&event->touch->base, event->x, event->y, &lx, &ly);

	struct wlr_surface *surface = NULL;
	double sx = 0, sy = 0;
	struct wlr_scene_node *node = NULL;
	struct polluxdesk_toplevel *toplevel = desktop_toplevel_at(server,
		lx, ly, &surface, &sx, &sy, &node);
	if (toplevel == NULL || surface == NULL) {
		return;
	}

	power_note_activity(server);
	wlr_seat_touch_notify_down(server->seat, surface, event->time_msec,
		event->touch_id, sx, sy);
}

static void server_cursor_touch_motion(struct wl_listener *listener,
		void *data) {
	struct polluxdesk_server *server =
		wl_container_of(listener, server, cursor_touch_motion);
	struct wlr_touch_motion_event *event = data;

	if (wlr_seat_touch_get_point(server->seat, event->touch_id) == NULL) {
		return;
	}

	double lx, ly;
	wlr_cursor_absolute_to_layout_coords(server->cursor,
		&event->touch->base, event->x, event->y, &lx, &ly);

	struct wlr_surface *surface = NULL;
	double sx = 0, sy = 0;
	struct wlr_scene_node *node = NULL;
	struct polluxdesk_toplevel *toplevel = desktop_toplevel_at(server,
		lx, ly, &surface, &sx, &sy, &node);
	if (toplevel != NULL && surface != NULL) {
		wlr_seat_touch_point_focus(server->seat, surface,
			event->time_msec, event->touch_id, sx, sy);
		wlr_seat_touch_notify_motion(server->seat, event->time_msec,
			event->touch_id, sx, sy);
	} else {
		wlr_seat_touch_point_clear_focus(server->seat,
			event->time_msec, event->touch_id);
	}

	power_note_activity(server);
}

static void server_cursor_touch_up(struct wl_listener *listener,
		void *data) {
	struct polluxdesk_server *server =
		wl_container_of(listener, server, cursor_touch_up);
	struct wlr_touch_up_event *event = data;

	if (wlr_seat_touch_get_point(server->seat, event->touch_id) == NULL) {
		return;
	}

	power_note_activity(server);
	wlr_seat_touch_notify_up(server->seat, event->time_msec,
		event->touch_id);
}

static void server_cursor_touch_frame(struct wl_listener *listener,
		void *data) {
	struct polluxdesk_server *server =
		wl_container_of(listener, server, cursor_touch_frame);
	(void)data;
	wlr_seat_touch_notify_frame(server->seat);
}


static void server_cursor_button(struct wl_listener *listener, void *data) {
	/* This event is forwarded by the cursor when a pointer emits a button
	 * event. Button presses on the server-drawn titlebar stay in the
	 * compositor: titlebar = move, traffic lights = close/minimize/fullscreen. */
	struct polluxdesk_server *server =
		wl_container_of(listener, server, cursor_button);
	struct wlr_pointer_button_event *event = data;
	power_note_activity(server);

	if (event->state == WL_POINTER_BUTTON_STATE_RELEASED) {
		if (server->xwayland_dragging != NULL) {
			xwayland_view_end_drag(server);
			return;
		}
		/* The window menu swallows the release that belongs to a press it
		 * already handled, so the client never sees a half-click. */
		if (server->window_menu_open) {
			return;
		}
		struct polluxdesk_toplevel *maximize_target =
			server->cursor_mode == POLLUXDESK_CURSOR_MOVE &&
			server->maximize_preview_active
				? server->grabbed_toplevel : NULL;
		wlr_seat_pointer_notify_button(server->seat,
			event->time_msec, event->button, event->state);
		reset_cursor_mode(server);
		if (maximize_target != NULL) {
			toggle_maximize(maximize_target);
		}
		return;
	}

	/* An open window menu is modal: a left click chooses an item (or closes
	 * it when it lands in the padding), and anything else dismisses it. The
	 * click is not forwarded. */
	if (server->window_menu_open) {
		if (event->button == BTN_LEFT) {
			window_menu_update_hover(server,
				server->cursor->x, server->cursor->y);
			const int item = server->window_menu_hover;
			if (item >= 0) {
				window_menu_activate(server, item);
			} else {
				window_menu_close(server);
			}
		} else {
			window_menu_close(server);
		}
		return;
	}

	/* A press outside an open overlay (Launchpad / Spotlight) dismisses it,
	 * then the press continues to whatever it landed on. Clicking an app
	 * already closes it through focus_toplevel(), but the desktop wallpaper
	 * and the dock never take focus -- without this, an overlay opened over
	 * them would stay up until Escape. */
	struct polluxdesk_toplevel *open_overlay = server_get_overlay(server);
	if (open_overlay != NULL) {
		struct wlr_box overlay_box;
		toplevel_visible_box(open_overlay, &overlay_box);
		const bool inside_overlay =
			server->cursor->x >= overlay_box.x &&
			server->cursor->x < overlay_box.x + overlay_box.width &&
			server->cursor->y >= overlay_box.y &&
			server->cursor->y < overlay_box.y + overlay_box.height;
		if (!inside_overlay) {
			wlr_xdg_toplevel_send_close(open_overlay->xdg_toplevel);
		}
	}

	if (event->button == BTN_RIGHT) {
		double sx, sy;
		struct wlr_scene_node *node = NULL;
		struct polluxdesk_toplevel *toplevel = desktop_toplevel_at(server,
			server->cursor->x, server->cursor->y, NULL, &sx, &sy, &node);
		if (window_menu_open_at(server, toplevel,
				server->cursor->x, server->cursor->y)) {
			return;
		}
		/* Not a title bar: the right-click belongs to the client (or the
		 * desktop/dock shell's own context menu). */
		wlr_seat_pointer_notify_button(server->seat,
			event->time_msec, event->button, event->state);
		return;
	}

	if (event->button != BTN_LEFT) {
		wlr_seat_pointer_notify_button(server->seat,
			event->time_msec, event->button, event->state);
		return;
	}

	double sx, sy;
	struct wlr_scene_node *node = NULL;
	struct polluxdesk_toplevel *toplevel = desktop_toplevel_at(server,
		server->cursor->x, server->cursor->y, NULL, &sx, &sy, &node);
	if (toplevel == NULL) {
		struct polluxdesk_xwayland_view *xview =
			xwayland_view_from_node(server, node);
		if (xview != NULL) {
			if (xwayland_view_handle_titlebar_press(server, node)) {
				return;
			}
			focus_xwayland_view(xview);
		}
		wlr_seat_pointer_notify_button(server->seat,
			event->time_msec, event->button, event->state);
		return;
	}

	/* Server-side four-edge / four-corner resize: pressing on the visible
	 * border starts an interactive resize instead of passing the click to
	 * the client. */
	uint32_t resize_edges = toplevel_resize_edges_at(toplevel,
		server->cursor->x, server->cursor->y);
	if (resize_edges != 0) {
		focus_toplevel(toplevel);
		begin_interactive(toplevel, POLLUXDESK_CURSOR_RESIZE, resize_edges);
		return;
	}

	/* The soft shadow belongs to the compositor chrome, not to the
	 * window: clicks on it must not focus or move the window. Same for
	 * the rounded-corner wallpaper masks. */
	bool is_corner = false;
	for (int i = 0; i < 4; ++i) {
		if (node == &toplevel->corners[i]->node) {
			is_corner = true;
			break;
		}
	}
	if (is_corner || node == &toplevel->shadow->node) {
		wlr_seat_pointer_notify_button(server->seat,
			event->time_msec, event->button, event->state);
		return;
	}
	/* A click on the desktop wallpaper is outside the overlay. The desktop
	 * shell deliberately never takes keyboard focus, so focus_toplevel() alone
	 * cannot trigger the normal overlay dismissal path. */
	if (toplevel->is_desktop) {
		struct polluxdesk_toplevel *overlay = server_get_overlay(server);
		if (overlay != NULL) {
			wlr_xdg_toplevel_send_close(overlay->xdg_toplevel);
		}
	}

	focus_toplevel(toplevel);

	if ((node == &toplevel->titlebar->node ||
			node == &toplevel->title_text->node) && !toplevel->fullscreen) {
		/* Drag the window by its compositor titlebar, macOS style. */
		begin_interactive(toplevel, POLLUXDESK_CURSOR_MOVE, 0);
		return;
	}

	int button = titlebar_button_at(toplevel, node);
	wlr_log(WLR_INFO, "titlebar click type=%d button=%d title=%s at %.0f,%.0f",
		node->type, button,
		toplevel->xdg_toplevel->title ? toplevel->xdg_toplevel->title : "(null)",
		server->cursor->x, server->cursor->y);
	if (button == POLLUXDESK_BUTTON_CLOSE) {
		wlr_log(WLR_INFO, "sending xdg close to %s",
			toplevel->xdg_toplevel->title ? toplevel->xdg_toplevel->title : "(null)");
		wlr_xdg_toplevel_send_close(toplevel->xdg_toplevel);
		return;
	} else if (button == POLLUXDESK_BUTTON_MINIMIZE) {
		minimize_toplevel(toplevel);
		return;
	} else if (button == POLLUXDESK_BUTTON_FULLSCREEN) {
		toggle_fullscreen(toplevel);
		return;
	}

	/* App content: pass the event through to the current pointer focus. */
	wlr_seat_pointer_notify_button(server->seat,
		event->time_msec, event->button, event->state);
}

static void server_cursor_axis(struct wl_listener *listener, void *data) {
	/* This event is forwarded by the cursor when a pointer emits an axis event,
	 * for example when you move the scroll wheel. */
	struct polluxdesk_server *server =
		wl_container_of(listener, server, cursor_axis);
	struct wlr_pointer_axis_event *event = data;
	power_note_activity(server);
	/* Notify the client with pointer focus of the axis event. */
	wlr_seat_pointer_notify_axis(server->seat,
			event->time_msec, event->orientation, event->delta,
			event->delta_discrete, event->source, event->relative_direction);
}

static void server_cursor_frame(struct wl_listener *listener, void *data) {
	/* This event is forwarded by the cursor when a pointer emits an frame
	 * event. Frame events are sent after regular pointer events to group
	 * multiple events together. For instance, two axis events may happen at the
	 * same time, in which case a frame event won't be sent in between. */
	struct polluxdesk_server *server =
		wl_container_of(listener, server, cursor_frame);
	/* Notify the client with pointer focus of the frame event. */
	wlr_seat_pointer_notify_frame(server->seat);
}

/* Recompute the circular dimmer from the fields loaded by
 * reload_user_settings().  The buffer is only regenerated when its diameter
 * or alpha changes; moving it just updates the scene node position. */
static void spot_fix_update(struct polluxdesk_server *server) {
	if (server->spot_fix_tree == NULL || server->spot_fix_buffer == NULL) {
		return;
	}
	const int diameter = server->spot_fix_diameter;
	const int brightness = server->spot_fix_brightness;
	if (!server->spot_fix_enabled || diameter < 2 || brightness >= 100) {
		wlr_scene_node_set_enabled(&server->spot_fix_buffer->node, false);
		return;
	}
	if (server->spot_fix_applied_diameter != diameter ||
			server->spot_fix_applied_brightness != brightness) {
		struct wlr_buffer *buffer =
			spot_fix_mask_buffer_create(diameter, 100 - brightness);
		if (buffer == NULL) {
			return;
		}
		wlr_scene_buffer_set_buffer(server->spot_fix_buffer, buffer);
		wlr_buffer_drop(buffer);
		server->spot_fix_applied_diameter = diameter;
		server->spot_fix_applied_brightness = brightness;
	}
	struct wlr_box box;
	server_get_output_box(server, &box);
	const int centre_x = box.x + server->spot_fix_x;
	const int centre_y = box.y + server->spot_fix_y;
	wlr_scene_node_set_position(&server->spot_fix_buffer->node,
		centre_x - diameter / 2, centre_y - diameter / 2);
	wlr_scene_node_set_enabled(&server->spot_fix_buffer->node, true);
	wlr_scene_node_raise_to_top(&server->spot_fix_tree->node);
}

/* Reload the small user configuration written by polluxdesk_settings. This is
 * deliberately file-based: the settings client remains a normal dui app and
 * does not need a private Wayland protocol just to change the wallpaper. */
static void reload_user_settings(struct polluxdesk_server *server) {
	const char *home = getenv("HOME");
	if (home == NULL) {
		return;
	}
	char path[1024];
	snprintf(path, sizeof(path), "%s/.config/polluxdesk/settings.conf", home);
	FILE *file = fopen(path, "r");
	if (file == NULL) {
		return;
	}
	char wallpaper[32] = "";
	int wanted_width = 0;
	int wanted_height = 0;
	int display_battery = server->display_sleep_battery_min;
	int display_ac = server->display_sleep_ac_min;
	int sleep_battery = server->sleep_battery_min;
	int sleep_ac = server->sleep_ac_min;
	bool low_power = server->low_power_mode;
	int spot_fix_x = -1;
	int spot_fix_y = -1;
	int spot_fix_diameter = 120;
	int spot_fix_brightness = 60;
	bool spot_fix_enabled = false;
	char line[128];
	while (fgets(line, sizeof(line), file) != NULL) {
		int value = 0;
		if (strncmp(line, "wallpaper=", 10) == 0) {
			sscanf(line + 10, "%31s", wallpaper);
		} else if (strncmp(line, "resolution=", 11) == 0) {
			sscanf(line + 11, "%dx%d", &wanted_width, &wanted_height);
		} else if (strncmp(line, "display_sleep_battery=", 22) == 0 &&
				sscanf(line + 22, "%d", &value) == 1 && value >= 0) {
			display_battery = value;
		} else if (strncmp(line, "display_sleep_ac=", 17) == 0 &&
				sscanf(line + 17, "%d", &value) == 1 && value >= 0) {
			display_ac = value;
		} else if (strncmp(line, "sleep_battery=", 14) == 0 &&
				sscanf(line + 14, "%d", &value) == 1 && value >= 0) {
			sleep_battery = value;
		} else if (strncmp(line, "sleep_ac=", 9) == 0 &&
				sscanf(line + 9, "%d", &value) == 1 && value >= 0) {
			sleep_ac = value;
		} else if (strncmp(line, "low_power_mode=", 15) == 0) {
			int enabled = 0;
			if (sscanf(line + 15, "%d", &enabled) == 1) {
				low_power = enabled != 0;
			}
		} else if (strncmp(line, "spot_fix_enabled=", 17) == 0) {
			int enabled = 0;
			if (sscanf(line + 17, "%d", &enabled) == 1) {
				spot_fix_enabled = enabled != 0;
			}
		} else if (strncmp(line, "spot_fix_x=", 11) == 0) {
			sscanf(line + 11, "%d", &spot_fix_x);
		} else if (strncmp(line, "spot_fix_y=", 11) == 0) {
			sscanf(line + 11, "%d", &spot_fix_y);
		} else if (strncmp(line, "spot_fix_diameter=", 18) == 0) {
			sscanf(line + 18, "%d", &spot_fix_diameter);
		} else if (strncmp(line, "spot_fix_brightness=", 20) == 0) {
			sscanf(line + 20, "%d", &spot_fix_brightness);
		}
	}
	fclose(file);

	/* One day is longer than any sensible timeout; the cap keeps a typo from
	 * scheduling the next sleep in 2087. */
	server->display_sleep_battery_min =
		display_battery > 1440 ? 1440 : display_battery;
	server->display_sleep_ac_min = display_ac > 1440 ? 1440 : display_ac;
	server->sleep_battery_min = sleep_battery > 1440 ? 1440 : sleep_battery;
	server->sleep_ac_min = sleep_ac > 1440 ? 1440 : sleep_ac;
	server->low_power_mode = low_power;

	struct wlr_box spot_box;
	server_get_output_box(server, &spot_box);
	if (spot_fix_x < 0) { spot_fix_x = spot_box.x + spot_box.width / 2; }
	if (spot_fix_y < 0) { spot_fix_y = spot_box.y + spot_box.height / 2; }
	if (spot_fix_diameter < 0) { spot_fix_diameter = 0; }
	if (spot_fix_diameter > 1024) { spot_fix_diameter = 1024; }
	if (spot_fix_brightness < 0) { spot_fix_brightness = 0; }
	if (spot_fix_brightness > 100) { spot_fix_brightness = 100; }
	server->spot_fix_enabled = spot_fix_enabled;
	server->spot_fix_x = spot_fix_x;
	server->spot_fix_y = spot_fix_y;
	server->spot_fix_diameter = spot_fix_diameter;
	server->spot_fix_brightness = spot_fix_brightness;
	spot_fix_update(server);

	if (strcmp(wallpaper, "purple") == 0) {
		gBackgroundTop[0] = 0.48f; gBackgroundTop[1] = 0.35f; gBackgroundTop[2] = 0.78f;
		gBackgroundBottom[0] = 0.92f; gBackgroundBottom[1] = 0.70f; gBackgroundBottom[2] = 0.88f;
	} else if (strcmp(wallpaper, "dark") == 0) {
		gBackgroundTop[0] = 0.06f; gBackgroundTop[1] = 0.08f; gBackgroundTop[2] = 0.14f;
		gBackgroundBottom[0] = 0.20f; gBackgroundBottom[1] = 0.23f; gBackgroundBottom[2] = 0.32f;
	} else if (strcmp(wallpaper, "green") == 0) {
		gBackgroundTop[0] = 0.20f; gBackgroundTop[1] = 0.55f; gBackgroundTop[2] = 0.48f;
		gBackgroundBottom[0] = 0.78f; gBackgroundBottom[1] = 0.91f; gBackgroundBottom[2] = 0.70f;
	} else {
		gBackgroundTop[0] = 0.44f; gBackgroundTop[1] = 0.66f; gBackgroundTop[2] = 0.97f;
		gBackgroundBottom[0] = 0.91f; gBackgroundBottom[1] = 0.93f; gBackgroundBottom[2] = 0.98f;
	}

	struct polluxdesk_output *output;
	wl_list_for_each(output, &server->outputs, link) {
		output->background_width = 0;
		if (wanted_width <= 0 || wanted_height <= 0) {
			continue;
		}
		struct wlr_output_mode *mode;
		wl_list_for_each(mode, &output->wlr_output->modes, link) {
			if (mode->width != wanted_width || mode->height != wanted_height) {
				continue;
			}
			struct wlr_output_state state;
			wlr_output_state_init(&state);
			wlr_output_state_set_mode(&state, mode);
			wlr_output_commit_state(output->wlr_output, &state);
			wlr_output_state_finish(&state);
			break;
		}
	}
}

/* Settings writes the file atomically; a signal normally tells us sooner, but
 * a hand-edited file has no sender, so the idle timer also checks the mtime.
 * Reloading only when it changed keeps the once-a-second tick cheap. */
static void maybe_reload_power_settings(struct polluxdesk_server *server) {
	const char *home = getenv("HOME");
	if (home == NULL) {
		return;
	}
	char path[1024];
	struct stat st;
	snprintf(path, sizeof(path), "%s/.config/polluxdesk/settings.conf", home);
	if (stat(path, &st) != 0 || st.st_mtime == server->power_settings_mtime) {
		return;
	}
	server->power_settings_mtime = st.st_mtime;
	reload_user_settings(server);
}

/* One-second idle clock.  Blanking is driven from here rather than from
 * client-visible idle notifications so it works even when nothing is on screen
 * to receive them. */
static int power_timer_cb(void *data) {
	struct polluxdesk_server *server = data;
	maybe_reload_power_settings(server);

	const double now = power_now_seconds();
	if (server->sleep_requested) {
		/* If the timer runs again after five seconds, the suspend call has
		 * either returned (resumed) or failed.  Wake the display and start a
		 * fresh idle period; otherwise the old, pre-suspend activity stamp
		 * would ask to sleep again immediately. */
		if (now - server->sleep_requested_at >= 5.0) {
			server->sleep_requested = false;
			server->last_activity = now;
			server->sleep_retry_at = now + 300.0;
			if (server->display_off) {
				power_set_display(server, true);
			}
			wlr_log(WLR_INFO, "power: resumed or suspend failed; idle clock reset");
		}
	} else if (server->idle_inhibitors > 0) {
		/* A video player or presentation asked to inhibit idle.  Keep the
		 * clock at zero so leaving the inhibitor does not blank instantly. */
		server->last_activity = now;
		if (server->display_off) {
			power_set_display(server, true);
		}
	} else {
		int ac = pollux_acpi_acline();
		if (ac < 0) {
			// No acline node: a machine that still reports a battery is
			// treated as portable (battery policy), a desktop as on mains.
			ac = pollux_acpi_battery_life() >= 0 ? 0 : 1;
		}
		int display_min = ac ? server->display_sleep_ac_min
				     : server->display_sleep_battery_min;
		int sleep_min = ac ? server->sleep_ac_min
				   : server->sleep_battery_min;
		/* Low Power Mode is a saver, so it may shorten a timeout but never
		 * lengthen one.  "Never" becomes the cap while the switch is on:
		 * that is the point of turning it on. */
		if (server->low_power_mode) {
			const int display_cap = ac ? 5 : 2;
			const int sleep_cap = ac ? 20 : 10;
			if (display_min <= 0 || display_min > display_cap) {
				display_min = display_cap;
			}
			if (sleep_min <= 0 || sleep_min > sleep_cap) {
				sleep_min = sleep_cap;
			}
		}
		const double idle = now - server->last_activity;

		if (display_min > 0 && idle >= (double)display_min * 60.0) {
			if (!server->display_off) {
				power_set_display(server, false);
			}
		} else if (server->display_off) {
			power_set_display(server, true);
		}

		if (sleep_min > 0 && idle >= (double)sleep_min * 60.0 &&
				now >= server->sleep_retry_at) {
			char token[64];
			if (pollux_power_send("suspend", "", token, sizeof(token))) {
				server->sleep_requested = true;
				server->sleep_requested_at = now;
				wlr_log(WLR_INFO,
					"power: idle %d min, requested suspend",
					sleep_min);
			} else {
				server->sleep_retry_at = now + 60.0;
				wlr_log(WLR_ERROR,
					"power: pollux-powerd is not running; sleep deferred");
			}
		}
	}

	wl_event_source_timer_update(server->power_timer, 1000);
	return 0;
}

static void output_frame(struct wl_listener *listener, void *data) {
	/* This function is called every time an output is ready to display a frame,
	 * generally at the output's refresh rate (e.g. 60Hz). */
	struct polluxdesk_output *output = wl_container_of(listener, output, frame);
	struct wlr_scene *scene = output->server->scene;
	/* A shell that died mid-grab would otherwise leave the window stranded
	 * on screen forever, so the wait is bounded. */
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	struct polluxdesk_toplevel *waiting;
	wl_list_for_each(waiting, &output->server->toplevels, link) {
		if (!waiting->pending_thumb) {
			continue;
		}
		if (now.tv_sec - waiting->thumb_since.tv_sec >= 2) {
			toplevel_finish_thumb(waiting);
			write_window_state(output->server);
		}
	}
	xwayland_finish_stale_thumbnails(output->server, &now);

	if (g_settings_reload) {
		g_settings_reload = 0;
		reload_user_settings(output->server);
	}

	struct wlr_scene_output *scene_output = wlr_scene_get_scene_output(
		scene, output->wlr_output);

	/* Keep the Big Sur gradient wallpaper in sync with output resizes. */
	update_background(output);

	/* The dimming spot must sit above everything.  Menus, the IME candidate
	 * strip and the snap preview can raise themselves during an event; by
	 * the time the scene is committed for this frame, re-assert the spot on
	 * top.  wlr_scene_node_raise_to_top() is a no-op when it already is the
	 * top child, so this costs nothing on an idle desktop. */
	if (output->server->spot_fix_tree != NULL) {
		wlr_scene_node_raise_to_top(&output->server->spot_fix_tree->node);
	}

	/* Render the scene only when something actually changed, and send
	 * frame_done only for rendered frames. Sending frame_done on every vblank
	 * made the dui shell repaint continuously at 100% CPU. */
	if (wlr_scene_output_needs_frame(scene_output)) {
		wlr_scene_output_commit(scene_output, NULL);
		struct timespec now;
		clock_gettime(CLOCK_MONOTONIC, &now);
		wlr_scene_output_send_frame_done(scene_output, &now);
	}
}

static void output_request_state(struct wl_listener *listener, void *data) {
	/* This function is called when the backend requests a new state for
	 * the output. For example, Wayland and X11 backends request a new mode
	 * when the output window is resized. */
	struct polluxdesk_output *output = wl_container_of(listener, output, request_state);
	const struct wlr_output_event_request_state *event = data;
	wlr_output_commit_state(output->wlr_output, event->state);
	update_background(output);
}

static void output_destroy(struct wl_listener *listener, void *data) {
	struct polluxdesk_output *output = wl_container_of(listener, output, destroy);

	wl_list_remove(&output->frame.link);
	wl_list_remove(&output->request_state.link);
	wl_list_remove(&output->destroy.link);
	wl_list_remove(&output->link);
	if (output->background_tree != NULL) {
		wlr_scene_node_destroy(&output->background_tree->node);
	}
	free(output);
}

static void server_new_output(struct wl_listener *listener, void *data) {
	/* This event is raised by the backend when a new output (aka a display or
	 * monitor) becomes available. */
	struct polluxdesk_server *server =
		wl_container_of(listener, server, new_output);
	struct wlr_output *wlr_output = data;

	/* Configures the output created by the backend to use our allocator
	 * and our renderer. Must be done once, before committing the output */
	wlr_output_init_render(wlr_output, server->allocator, server->renderer);

	/* The output may be disabled, switch it on. */
	struct wlr_output_state state;
	wlr_output_state_init(&state);
	wlr_output_state_set_enabled(&state, true);

	/* Some backends don't have modes. DRM+KMS does, and we need to set a mode
	 * before we can use the output. The mode is a tuple of (width, height,
	 * refresh rate), and each monitor supports only a specific set of modes. We
	 * just pick the monitor's preferred mode, a more sophisticated compositor
	 * would let the user configure it. */
	struct wlr_output_mode *mode = wlr_output_preferred_mode(wlr_output);
	if (mode != NULL) {
		wlr_output_state_set_mode(&state, mode);
	}

	/* Atomically applies the new output state. */
	wlr_output_commit_state(wlr_output, &state);
	wlr_output_state_finish(&state);

	/* Allocates and configures our state for this output */
	struct polluxdesk_output *output = calloc(1, sizeof(*output));
	output->wlr_output = wlr_output;
	output->server = server;

	/* Sets up a listener for the frame event. */
	output->frame.notify = output_frame;
	wl_signal_add(&wlr_output->events.frame, &output->frame);

	/* Sets up a listener for the state request event. */
	output->request_state.notify = output_request_state;
	wl_signal_add(&wlr_output->events.request_state, &output->request_state);

	/* Sets up a listener for the destroy event. */
	output->destroy.notify = output_destroy;
	wl_signal_add(&wlr_output->events.destroy, &output->destroy);

	wl_list_insert(&server->outputs, &output->link);

	/* Adds this to the output layout. The add_auto function arranges outputs
	 * from left-to-right in the order they appear. A more sophisticated
	 * compositor would let the user configure the arrangement of outputs in the
	 * layout.
	 *
	 * The output layout utility automatically adds a wl_output global to the
	 * display, which Wayland clients can see to find out information about the
	 * output (such as DPI, scale factor, manufacturer, etc).
	 */
	struct wlr_output_layout_output *l_output = wlr_output_layout_add_auto(server->output_layout,
		wlr_output);
	struct wlr_scene_output *scene_output = wlr_scene_output_create(server->scene, wlr_output);
	wlr_scene_output_layout_add_output(server->scene_layout, l_output, scene_output);

	/* Default mouse position: the middle of the primary output, so the
	 * greeter/desktop never starts with the cursor parked at (0,0). */
	if (!server->cursor_warped && wlr_output->width > 0 && wlr_output->height > 0) {
		struct wlr_box box;
		wlr_output_layout_get_box(server->output_layout, wlr_output, &box);
		wlr_cursor_warp(server->cursor, NULL,
			box.x + box.width / 2.0, box.y + box.height / 2.0);
		server->cursor_warped = true;
	}

	/* Big Sur gradient wallpaper drawn by the compositor (MIT-licensed
	 * wlroots scene rects), independent from the dui shell surface. */
	output->background_tree = wlr_scene_tree_create(&server->scene->tree);
	update_background(output);
}

static void xdg_toplevel_set_title(struct wl_listener *listener, void *data) {
	/* The dui Wayland client sets its title slightly after creation. Detect
	 * the desktop/login shell as soon as the title is known. */
	(void)data;
	struct polluxdesk_toplevel *toplevel = wl_container_of(listener, toplevel, set_title);
	toplevel_update_shell_flags(toplevel);
	const char *title = toplevel->xdg_toplevel->title;
	bool desktop_menu_open = toplevel->is_desktop && title != NULL &&
		strcmp(title, "PolluxOS Desktop (menu)") == 0;
	server_update_desktop_menu_layer(toplevel->server, toplevel,
		desktop_menu_open);
	if (toplevel->is_dock) {
		const char *area_text = title != NULL ? strstr(title, "(area:") : NULL;
		int menu_open = 0;
		if (area_text != NULL) {
			int x, y, width, height, radius;
			if (sscanf(area_text, "(area:%d,%d,%d,%d,%d;menu:%d)",
					&x, &y, &width, &height, &radius, &menu_open) == 6 &&
					width > 0 && height > 0) {
				toplevel->dock_hit_box = (struct wlr_box){
					.x = x, .y = y, .width = width, .height = height,
				};
				toplevel->dock_hit_radius = radius;
				toplevel->dock_hit_box_valid = true;
				toplevel->menu_open = menu_open != 0;
			}
		} else {
			toplevel->dock_hit_box_valid = false;
			toplevel->menu_open = title != NULL &&
				strcmp(title, "PolluxOS Dock (menu)") == 0;
		}
		toplevel_update_dock_glass(toplevel);
		server_raise_shell_layers(toplevel->server);
	}
	if (toplevel->is_menu_bar) {
		toplevel->menu_open = title != NULL &&
			strncmp(title, "PolluxOS MenuBar (menu:", 23) == 0;
		struct polluxdesk_toplevel *fullscreen =
			server_get_fullscreen(toplevel->server);
		if (fullscreen != NULL) {
			arrange_toplevel(fullscreen);
		}
		server_raise_shell_layers(toplevel->server);
	}

	/* The same one-way channel carries restore requests from the dock's
	 * minimized-window shelf: the shell retitles itself to
	 * "PolluxOS Desktop (restore:<id>)" and the compositor brings that window
	 * back. The shell drops the marker on its next timer tick, so this runs
	 * once per request rather than once per title change. */
	if (toplevel->is_desktop && title != NULL &&
			strncmp(title, "PolluxOS Desktop (restore:", 26) == 0) {
		restore_minimized(toplevel->server,
			strtoul(title + 26, NULL, 10));
	}
	if (toplevel->is_dock && title != NULL &&
			strncmp(title, "PolluxOS Dock (restore:", 23) == 0) {
		restore_minimized(toplevel->server,
			strtoul(title + 23, NULL, 10));
	}
	/* The shell has the thumbnail; the window can come down now. */
	if (toplevel->is_desktop && title != NULL &&
			strncmp(title, "PolluxOS Desktop (thumb-ready:", 30) == 0) {
		finish_pending_thumb(toplevel->server,
			strtoul(title + 30, NULL, 10));
	}
	if (toplevel->is_borderless && toplevel->xdg_toplevel->base->initialized) {
		struct wlr_box output_box;
		server_get_output_box(toplevel->server, &output_box);
		int surface_height = output_box.height;
		if (toplevel->is_menu_bar) {
			surface_height = POLLUXDESK_MENU_BAR_HEIGHT;
			if (toplevel->menu_open && title != NULL) {
				const char *height_text = strchr(title, ':');
				if (height_text != NULL) {
					int requested_height = atoi(height_text + 1);
					if (requested_height > surface_height) {
						surface_height = requested_height;
					}
				}
			}
			if (surface_height > output_box.height) {
				surface_height = output_box.height;
			}
		}
		wlr_xdg_toplevel_set_size(toplevel->xdg_toplevel,
			output_box.width, surface_height);
		wlr_scene_node_set_position(&toplevel->scene_tree->node,
			output_box.x, output_box.y);
	}
	arrange_toplevel(toplevel);
	write_window_state(toplevel->server);
}

static void xdg_toplevel_map(struct wl_listener *listener, void *data) {
	/* Called when the surface is mapped, or ready to display on-screen. */
	struct polluxdesk_toplevel *toplevel = wl_container_of(listener, toplevel, map);

	/* The session is starting under the login page, or the login page is on
	 * screen while the session shuts down: keep the new window out of the
	 * picture until the swap (see server_set_session_covered). */
	if (!toplevel->is_login_shell && (toplevel->server->session_covered ||
			toplevel->server->login_shell_visible)) {
		wlr_scene_node_set_enabled(&toplevel->scene_tree->node, false);
	}
	/* The login page paints out of view until it has its real page, and a new
	 * window maps on top of the scene tree: without this its bare first frame
	 * shows over the desktop for a frame on logout. The transition pump keeps
	 * asking it for frames while it is disabled. */
	if (toplevel->is_login_shell && !toplevel->server->login_shell_visible) {
		wlr_scene_node_set_enabled(&toplevel->scene_tree->node, false);
	}

	/* The dui shell is the desktop background: keep it at the bottom and never
	 * focus it. New application windows open centered in the work area, so the
	 * bottom never runs under the dock. */
	if (toplevel->is_desktop) {
		struct wlr_box output_box;
		server_get_output_box(toplevel->server, &output_box);
		wlr_scene_node_set_position(&toplevel->scene_tree->node,
			output_box.x, output_box.y);
	} else if (toplevel->is_borderless) {
		struct wlr_box output_box;
		server_get_output_box(toplevel->server, &output_box);
		wlr_scene_node_set_position(&toplevel->scene_tree->node,
			output_box.x, output_box.y);
	} else {
		struct wlr_box workarea_box, window_box;
		server_get_workarea_box(toplevel->server, &workarea_box);
		toplevel_visible_box(toplevel, &window_box);
		/* A client may choose an initial window larger than the work area.
		 * Centering alone cannot then keep the bottom above the dock: the
		 * clamp below has to anchor the titlebar at the work area top, so
		 * the bottom is still behind the dock.  Ask the client for a smaller
		 * content size (same convention as tile_toplevel(): workarea height
		 * minus the compositor titlebar). */
		if (window_box.width > workarea_box.width ||
		    window_box.height > workarea_box.height) {
			if (window_box.width > workarea_box.width)
				window_box.width = workarea_box.width;
			if (window_box.height > workarea_box.height)
				window_box.height = workarea_box.height;
			int contentHeight = window_box.height -
				toplevel_titlebar_height(toplevel);
			if (contentHeight > 0) {
				wlr_xdg_toplevel_set_size(toplevel->xdg_toplevel,
					(uint32_t)window_box.width,
					(uint32_t)contentHeight);
			}
		}
		int x = workarea_box.x + (workarea_box.width - window_box.width) / 2;
		int y = workarea_box.y + (workarea_box.height - window_box.height) / 2;
		if (x < workarea_box.x) { x = workarea_box.x; }
		if (y < workarea_box.y) { y = workarea_box.y; }
		/* Keep the bottom above the dock when it fits.  An oversized
		 * window must still keep its titlebar below the menu bar, so the
		 * final clamp never lifts the top above the work area. */
		if (y + window_box.height > workarea_box.y + workarea_box.height) {
			y = workarea_box.y + workarea_box.height - window_box.height;
			if (y < workarea_box.y) {
				y = workarea_box.y;
			}
		}
		wlr_scene_node_set_position(&toplevel->scene_tree->node,
			x, y);
		/* New app windows open on top of everything (macOS behavior),
		 * not buried under already-running windows. */
		wlr_scene_node_raise_to_top(&toplevel->scene_tree->node);
	}

	if (wl_list_empty(&toplevel->link)) {
		wl_list_insert(&toplevel->server->toplevels, &toplevel->link);
	}
	arrange_toplevel(toplevel);
	write_window_state(toplevel->server);
	focus_toplevel(toplevel);
	server_raise_shell_layers(toplevel->server);
	server_update_desktop_ready_marker(toplevel->server);
}

static void xdg_toplevel_unmap(struct wl_listener *listener, void *data) {
	/* Called when the surface is unmapped, and should no longer be shown. */
	struct polluxdesk_toplevel *toplevel = wl_container_of(listener, toplevel, unmap);
	if (toplevel->server->window_menu_open &&
			toplevel->server->window_menu_owner == toplevel) {
		window_menu_close(toplevel->server);
	}
	if (toplevel->server->hovered_titlebar_toplevel == toplevel) {
		server_set_titlebar_button_hover(toplevel->server, NULL, -1);
	}

	/* When the desktop shell exits (logout/restart), close every app window
	 * and overlay so they never leak onto the greeter or the next session. */
	if (toplevel->is_desktop) {
		struct polluxdesk_toplevel *app;
		struct polluxdesk_toplevel *tmp;
		wl_list_for_each_safe(app, tmp, &toplevel->server->toplevels, link) {
			if (app == toplevel || app->is_desktop) {
				continue;
			}
			if (app->is_dock || app->is_menu_bar) {
				wlr_xdg_toplevel_send_close(app->xdg_toplevel);
				continue;
			}
			if (app->is_borderless && !app->is_overlay) {
				continue;
			}
			wlr_xdg_toplevel_send_close(app->xdg_toplevel);
		}
	}

	/* Reset the cursor mode if the grabbed toplevel was unmapped. */
	if (toplevel == toplevel->server->grabbed_toplevel) {
		reset_cursor_mode(toplevel->server);
	}

	if (!wl_list_empty(&toplevel->link)) {
		wl_list_remove(&toplevel->link);
	}
	/* An xdg toplevel may be destroyed without ever mapping, or be unmapped
	 * more than once while the client tears down. Keep the list node in the
	 * canonical empty state so destroy/remap paths never unlink a zeroed node. */
	wl_list_init(&toplevel->link);
	write_window_state(toplevel->server);
	server_raise_shell_layers(toplevel->server);
	server_update_desktop_ready_marker(toplevel->server);
}

static void xdg_toplevel_commit(struct wl_listener *listener, void *data) {
	/* Called when a new surface state is committed. */
	struct polluxdesk_toplevel *toplevel = wl_container_of(listener, toplevel, commit);

	toplevel_update_shell_flags(toplevel);

	if (toplevel->xdg_toplevel->base->initial_commit) {
		/* When an xdg_surface performs an initial commit, the compositor must
		 * reply with a configure so the client can map the surface. The dui
		 * shells are configured to the output size; normal apps and the
		 * Launchpad overlay get 0x0 so the client chooses its own dimensions. */
		if (toplevel->is_menu_bar) {
			struct wlr_box output_box;
			server_get_output_box(toplevel->server, &output_box);
			wlr_xdg_toplevel_set_size(toplevel->xdg_toplevel,
				output_box.width, POLLUXDESK_MENU_BAR_HEIGHT);
		} else if (toplevel->is_desktop ||
				(toplevel->is_borderless && !toplevel->is_overlay)) {
			struct wlr_box output_box;
			server_get_output_box(toplevel->server, &output_box);
			wlr_xdg_toplevel_set_size(toplevel->xdg_toplevel,
				output_box.width, output_box.height);
		} else {
			wlr_xdg_toplevel_set_size(toplevel->xdg_toplevel, 0, 0);
		}
		return;
	}

	toplevel_update_shell_flags(toplevel);

	if (toplevel->is_desktop && !toplevel->alpha_debugged) {
		struct wlr_surface *surface = toplevel->xdg_toplevel->base->surface;
		struct wlr_buffer *buffer = surface->current.buffer;
		if (buffer != NULL) {
			void *data = NULL;
			uint32_t format = 0;
			size_t stride = 0;
			if (wlr_buffer_begin_data_ptr_access(buffer,
					WLR_BUFFER_DATA_PTR_ACCESS_READ, &data, &format, &stride)) {
				int nonzero = 0;
				int opaque = 0;
				int total = surface->current.width * surface->current.height;
				uint32_t *pixels = data;
				for (int i = 0; i < total; ++i) {
					uint8_t a = (pixels[i] >> 24) & 0xFF;
					if (a != 0) nonzero++;
					if (a == 0xFF) opaque++;
				}
				wlr_log(WLR_INFO, "PolluxOS Desktop buffer %dx%d fmt=0x%x "
					"nonzero_alpha=%d opaque=%d first=0x%08x",
					surface->current.width, surface->current.height, format,
					nonzero, opaque, pixels[0]);
				wlr_buffer_end_data_ptr_access(buffer);
			}
			toplevel->alpha_debugged = true;
		}
	}

	if (toplevel->decoration != NULL && toplevel->xdg_toplevel->base->initialized &&
			toplevel->decoration->scheduled_mode !=
				WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE) {
		/* wlr_xdg_toplevel_decoration_v1_set_mode() always schedules a
		 * configure, even when the mode is unchanged. Calling it from
		 * every commit therefore sent a configure after each frame, the
		 * client invalidated and committed again, and the two processes
		 * spun forever. Apply the mode once; request_mode still calls
		 * xdg_toplevel_decoration_apply() to answer later client asks. */
		xdg_toplevel_decoration_apply(toplevel);
	}
	if (toplevel->restore_geometry_pending &&
			toplevel->xdg_toplevel->base->geometry.width ==
				toplevel->restore_geo.width &&
			toplevel->xdg_toplevel->base->geometry.height ==
				toplevel->restore_geo.height) {
		toplevel->restore_geometry_pending = false;
	}
	arrange_toplevel(toplevel);

	struct wlr_surface *surface = toplevel->xdg_toplevel->base->surface;
	if (surface->current.buffer != NULL) {
		if (!toplevel->has_first_buffer) {
			toplevel->has_first_buffer = true;
			clock_gettime(CLOCK_MONOTONIC, &toplevel->first_buffer_at);
		}
		toplevel->frames_painted++;
		if (toplevel->frames_painted <= 2) {
			/* The second frame is the first one with real content: re-evaluate
			 * the login/desktop transition rules now (the marker and the shell
			 * layer visibility both depend on it). */
			server_raise_shell_layers(toplevel->server);
			server_update_desktop_ready_marker(toplevel->server);
		}
	}
}

static void xdg_toplevel_destroy(struct wl_listener *listener, void *data) {
	/* Called when the xdg_toplevel is destroyed. */
	struct polluxdesk_toplevel *toplevel = wl_container_of(listener, toplevel, destroy);
	if (toplevel->server->window_menu_open &&
			toplevel->server->window_menu_owner == toplevel) {
		window_menu_close(toplevel->server);
	}
	if (toplevel->server->hovered_titlebar_toplevel == toplevel) {
		server_set_titlebar_button_hover(toplevel->server, NULL, -1);
	}

	wl_list_remove(&toplevel->map.link);
	wl_list_remove(&toplevel->unmap.link);
	wl_list_remove(&toplevel->commit.link);
	wl_list_remove(&toplevel->set_title.link);
	wl_list_remove(&toplevel->destroy.link);
	wl_list_remove(&toplevel->request_move.link);
	wl_list_remove(&toplevel->request_resize.link);
	wl_list_remove(&toplevel->request_maximize.link);
	wl_list_remove(&toplevel->request_fullscreen.link);
	if (toplevel->decoration != NULL) {
		wl_list_remove(&toplevel->decoration_request_mode.link);
		wl_list_remove(&toplevel->decoration_destroy.link);
		toplevel->decoration = NULL;
	}
	if (!wl_list_empty(&toplevel->link)) {
		wl_list_remove(&toplevel->link);
	}
	wl_list_init(&toplevel->link);
	wlr_scene_node_destroy(&toplevel->scene_tree->node);
	for (int i = 0; i < 3; ++i) {
		for (int state = 0; state < 2; ++state) {
			if (toplevel->titlebar_button_buffers[i][state] != NULL) {
				wlr_buffer_drop(toplevel->titlebar_button_buffers[i][state]);
			}
		}
	}
	/* After the node has left the list, so the walk above cannot reach it,
	 * and before the free. */
	write_window_state(toplevel->server);
	server_raise_shell_layers(toplevel->server);
	server_update_desktop_ready_marker(toplevel->server);
	free(toplevel->title_text_value);
	free(toplevel);
}

static void begin_interactive(struct polluxdesk_toplevel *toplevel,
		enum polluxdesk_cursor_mode mode, uint32_t edges) {
	/* This function sets up an interactive move or resize operation, where the
	 * compositor stops propagating pointer events to clients and instead
	 * consumes them itself, to move or resize windows. */
	struct polluxdesk_server *server = toplevel->server;
	server->grabbed_toplevel = toplevel;
	server->cursor_mode = mode;
	server->maximize_restore_pending =
		mode == POLLUXDESK_CURSOR_MOVE && toplevel->maximized;
	server->maximize_restore_start_x = server->cursor->x;
	server->maximize_restore_start_y = server->cursor->y;
	server->drag_last_x = server->cursor->x;
	server->drag_last_y = server->cursor->y;
	clock_gettime(CLOCK_MONOTONIC, &server->drag_last_time);
	server->drag_pending_x = server->drag_pending_y = 0.0;
	server->drag_pending_token_x = server->drag_pending_token_y = 0;
	server->drag_released_token_x = server->drag_released_token_y = 0;
	server->drag_released_sign_x = server->drag_released_sign_y = 0;

	if (mode == POLLUXDESK_CURSOR_MOVE) {
		server->grab_x = server->cursor->x - toplevel->scene_tree->node.x;
		server->grab_y = server->cursor->y - toplevel->scene_tree->node.y;
	} else {
		struct wlr_box vis;
		toplevel_visible_box(toplevel, &vis);

		double border_x = vis.x +
			((edges & WLR_EDGE_RIGHT) ? vis.width : 0);
		double border_y = vis.y +
			((edges & WLR_EDGE_BOTTOM) ? vis.height : 0);
		server->grab_x = server->cursor->x - border_x;
		server->grab_y = server->cursor->y - border_y;

		server->grab_geobox = vis;
		server->resize_edges = edges;
	}
}

static void xdg_toplevel_request_move(
		struct wl_listener *listener, void *data) {
	/* This event is raised when a client would like to begin an interactive
	 * move, typically because the user clicked on their client-side
	 * decorations. Note that a more sophisticated compositor should check the
	 * provided serial against a list of button press serials sent to this
	 * client, to prevent the client from requesting this whenever they want. */
	struct polluxdesk_toplevel *toplevel = wl_container_of(listener, toplevel, request_move);
	begin_interactive(toplevel, POLLUXDESK_CURSOR_MOVE, 0);
}

static void xdg_toplevel_request_resize(
		struct wl_listener *listener, void *data) {
	/* This event is raised when a client would like to begin an interactive
	 * resize, typically because the user clicked on their client-side
	 * decorations. Note that a more sophisticated compositor should check the
	 * provided serial against a list of button press serials sent to this
	 * client, to prevent the client from requesting this whenever they want. */
	struct wlr_xdg_toplevel_resize_event *event = data;
	struct polluxdesk_toplevel *toplevel = wl_container_of(listener, toplevel, request_resize);
	begin_interactive(toplevel, POLLUXDESK_CURSOR_RESIZE, event->edges);
}

static void xdg_toplevel_request_maximize(
		struct wl_listener *listener, void *data) {
	/* This event is raised when a client would like to maximize itself,
	 * typically because the user clicked on the maximize button on client-side
	 * decorations. polluxdesk doesn't support maximization, but to conform to
	 * xdg-shell protocol we still must send a configure.
	 * wlr_xdg_surface_schedule_configure() is used to send an empty reply.
	 * However, if the request was sent before an initial commit, we don't do
	 * anything and let the client finish the initial surface setup. */
	struct polluxdesk_toplevel *toplevel =
		wl_container_of(listener, toplevel, request_maximize);
	if (toplevel->xdg_toplevel->base->initialized) {
		wlr_xdg_surface_schedule_configure(toplevel->xdg_toplevel->base);
	}
}

static void xdg_toplevel_request_fullscreen(
		struct wl_listener *listener, void *data) {
	/* Just as with request_maximize, we must send a configure here. */
	struct polluxdesk_toplevel *toplevel =
		wl_container_of(listener, toplevel, request_fullscreen);
	if (toplevel->xdg_toplevel->base->initialized) {
		wlr_xdg_surface_schedule_configure(toplevel->xdg_toplevel->base);
	}
}

static void server_new_xdg_toplevel(struct wl_listener *listener, void *data) {
	/* This event is raised when a client creates a new toplevel (application window). */
	struct polluxdesk_server *server = wl_container_of(listener, server, new_xdg_toplevel);
	struct wlr_xdg_toplevel *xdg_toplevel = data;

	/* Allocate a polluxdesk_toplevel for this surface. The window scene tree
	 * has two separated children: the compositor-drawn titlebar (server side,
	 * like macOS/Windows) and the client-drawn content surface. */
	struct polluxdesk_toplevel *toplevel = calloc(1, sizeof(*toplevel));
	wl_list_init(&toplevel->link);
	toplevel->server = server;
	toplevel->xdg_toplevel = xdg_toplevel;
	toplevel_update_shell_flags(toplevel);

	toplevel->scene_tree = wlr_scene_tree_create(&server->scene->tree);
	toplevel->scene_tree->node.data = toplevel;

	/* Compositor-owned soft shadow, painted before chrome and content.
	 * The actual pixmap is generated on the first arrange_toplevel(). */
	toplevel->shadow = wlr_scene_buffer_create(toplevel->scene_tree, NULL);
	toplevel->shadow->node.data = toplevel;
	wlr_scene_node_set_enabled(&toplevel->shadow->node, false);
	const float white[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
	toplevel->content_background = wlr_scene_rect_create(
		toplevel->scene_tree, 1, 1, white);
	toplevel->content_background->node.data = toplevel;

	toplevel->content_tree =
		wlr_scene_xdg_surface_create(toplevel->scene_tree, xdg_toplevel->base);
	toplevel->content_tree->node.data = toplevel;
	xdg_toplevel->base->data = toplevel->content_tree;

	toplevel->titlebar = wlr_scene_rect_create(toplevel->scene_tree, 0, 0,
		kTitlebarColor);
	toplevel->titlebar->node.data = toplevel;
	toplevel->titlebar_line = wlr_scene_rect_create(toplevel->scene_tree, 0, 0,
		kTitlebarLineColor);
	toplevel->titlebar_line->node.data = toplevel;
	wlr_scene_node_set_enabled(&toplevel->titlebar_line->node, false);
	toplevel->title_text = wlr_scene_buffer_create(toplevel->scene_tree, NULL);
	toplevel->title_text->node.data = toplevel;
	wlr_scene_node_set_enabled(&toplevel->title_text->node, false);
	for (int i = 0; i < 3; ++i) {
		/* Circular macOS traffic lights: small pre-rendered disc textures. */
		toplevel->titlebar_buttons[i] =
			wlr_scene_buffer_create(toplevel->scene_tree, NULL);
		toplevel->titlebar_button_buffers[i][0] =
			circle_button_buffer_create(kInactiveButtonColor,
				POLLUXDESK_BUTTON_SIZE);
		toplevel->titlebar_button_buffers[i][1] =
			circle_button_buffer_create(kButtonColors[i],
				POLLUXDESK_BUTTON_SIZE);
		if (toplevel->titlebar_button_buffers[i][0] != NULL) {
			wlr_scene_buffer_set_buffer(toplevel->titlebar_buttons[i],
				toplevel->titlebar_button_buffers[i][0]);
		}
		toplevel->titlebar_buttons[i]->node.data = toplevel;
		toplevel->titlebar_button_glyphs[i] =
			wlr_scene_buffer_create(toplevel->scene_tree, NULL);
		struct wlr_buffer *glyph = titlebar_button_glyph_buffer_create(i);
		if (glyph != NULL) {
			wlr_scene_buffer_set_buffer(toplevel->titlebar_button_glyphs[i], glyph);
			wlr_buffer_drop(glyph);
		}
		toplevel->titlebar_button_glyphs[i]->node.data = toplevel;
		wlr_scene_node_set_enabled(
			&toplevel->titlebar_button_glyphs[i]->node, false);
	}

	/* Rounded-corner masks; painted last so they cover the titlebar and the
	 * client content edges. The pixmaps are generated in arrange_toplevel(). */
	for (int i = 0; i < 4; ++i) {
		toplevel->corners[i] = wlr_scene_buffer_create(toplevel->scene_tree, NULL);
		toplevel->corners[i]->node.data = toplevel;
		wlr_scene_node_set_enabled(&toplevel->corners[i]->node, false);
	}

	/* Listen to the various events it can emit */
	toplevel->map.notify = xdg_toplevel_map;
	wl_signal_add(&xdg_toplevel->base->surface->events.map, &toplevel->map);
	toplevel->unmap.notify = xdg_toplevel_unmap;
	wl_signal_add(&xdg_toplevel->base->surface->events.unmap, &toplevel->unmap);
	toplevel->commit.notify = xdg_toplevel_commit;
	wl_signal_add(&xdg_toplevel->base->surface->events.commit, &toplevel->commit);
	toplevel->set_title.notify = xdg_toplevel_set_title;
	wl_signal_add(&xdg_toplevel->events.set_title, &toplevel->set_title);

	toplevel->destroy.notify = xdg_toplevel_destroy;
	wl_signal_add(&xdg_toplevel->events.destroy, &toplevel->destroy);

	/* cotd */
	toplevel->request_move.notify = xdg_toplevel_request_move;
	wl_signal_add(&xdg_toplevel->events.request_move, &toplevel->request_move);
	toplevel->request_resize.notify = xdg_toplevel_request_resize;
	wl_signal_add(&xdg_toplevel->events.request_resize, &toplevel->request_resize);
	toplevel->request_maximize.notify = xdg_toplevel_request_maximize;
	wl_signal_add(&xdg_toplevel->events.request_maximize, &toplevel->request_maximize);
	toplevel->request_fullscreen.notify = xdg_toplevel_request_fullscreen;
	wl_signal_add(&xdg_toplevel->events.request_fullscreen, &toplevel->request_fullscreen);
}

/* PolluxOS owns every window titlebar.  Clients that ask for CLIENT_SIDE
 * decoration (Chromium, Electron, some GTK/Qt apps) are answered with
 * SERVER_SIDE so the compositor draws the macOS-style titlebar and traffic
 * lights for them too, just like the desktop shell and dui windows. */
static void xdg_toplevel_decoration_apply(struct polluxdesk_toplevel *toplevel) {
	struct wlr_xdg_toplevel_decoration_v1 *decoration = toplevel->decoration;
	if (decoration == NULL) {
		return;
	}
	wlr_xdg_toplevel_decoration_v1_set_mode(decoration,
		WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
	toplevel->client_side_decorated = false;
}

static void xdg_toplevel_decoration_request_mode(struct wl_listener *listener, void *data) {
	struct polluxdesk_toplevel *toplevel =
		wl_container_of(listener, toplevel, decoration_request_mode);
	(void)data;
	if (toplevel->xdg_toplevel->base->initialized) {
		xdg_toplevel_decoration_apply(toplevel);
		arrange_toplevel(toplevel);
	}
}

static void xdg_toplevel_decoration_destroy(struct wl_listener *listener, void *data) {
	struct polluxdesk_toplevel *toplevel =
		wl_container_of(listener, toplevel, decoration_destroy);
	(void)data;
	/* Do not arrange here: the decoration is normally destroyed while its
	 * toplevel is being torn down (a client that disconnects or crashes hits
	 * this path), and touching the scene tree of a window that is on its way
	 * out crashed the compositor. The toplevel teardown arranges what is left;
	 * a client that keeps the window simply requests a mode again. */
	wl_list_remove(&toplevel->decoration_request_mode.link);
	wl_list_remove(&toplevel->decoration_destroy.link);
	toplevel->decoration = NULL;
	toplevel->client_side_decorated = false;
}

static void server_new_xdg_decoration(struct wl_listener *listener, void *data) {
	/* The client creates a decoration object to negotiate who draws the
	 * titlebar. The mode is applied once the xdg surface is initialized
	 * (setting it here would schedule a configure on an uninitialized surface
	 * and crash), so the request is remembered and applied from the commit
	 * handler and from request_mode. */
	(void)listener;
	struct wlr_xdg_toplevel_decoration_v1 *decoration = data;
	struct wlr_xdg_toplevel *xdg_toplevel = decoration->toplevel;
	if (xdg_toplevel->base->data == NULL) {
		return;
	}
	struct wlr_scene_tree *content = xdg_toplevel->base->data;
	struct polluxdesk_toplevel *toplevel = content->node.data;
	if (toplevel->decoration != NULL) {
		return;
	}
	toplevel->decoration = decoration;
	toplevel->decoration_request_mode.notify = xdg_toplevel_decoration_request_mode;
	wl_signal_add(&decoration->events.request_mode,
		&toplevel->decoration_request_mode);
	toplevel->decoration_destroy.notify = xdg_toplevel_decoration_destroy;
	wl_signal_add(&decoration->events.destroy, &toplevel->decoration_destroy);
	if (xdg_toplevel->base->initialized) {
		xdg_toplevel_decoration_apply(toplevel);
	}
}

static void xdg_popup_commit(struct wl_listener *listener, void *data) {
	/* Called when a new surface state is committed. */
	struct polluxdesk_popup *popup = wl_container_of(listener, popup, commit);

	if (popup->xdg_popup->base->initial_commit) {
		/* When an xdg_surface performs an initial commit, the compositor must
		 * reply with a configure so the client can map the surface.
		 * polluxdesk sends an empty configure. A more sophisticated compositor
		 * might change an xdg_popup's geometry to ensure it's not positioned
		 * off-screen, for example. */
		wlr_xdg_surface_schedule_configure(popup->xdg_popup->base);
	}
}

static void xdg_popup_destroy(struct wl_listener *listener, void *data) {
	/* Called when the xdg_popup is destroyed. */
	struct polluxdesk_popup *popup = wl_container_of(listener, popup, destroy);

	wl_list_remove(&popup->commit.link);
	wl_list_remove(&popup->destroy.link);

	free(popup);
}

static void server_new_xdg_popup(struct wl_listener *listener, void *data) {
	/* This event is raised when a client creates a new popup. */
	struct wlr_xdg_popup *xdg_popup = data;

	struct polluxdesk_popup *popup = calloc(1, sizeof(*popup));
	popup->xdg_popup = xdg_popup;

	/* We must add xdg popups to the scene graph so they get rendered. The
	 * wlroots scene graph provides a helper for this, but to use it we must
	 * provide the proper parent scene node of the xdg popup. To enable this,
	 * we always set the user data field of xdg_surfaces to the corresponding
	 * scene node. */
	struct wlr_xdg_surface *parent = wlr_xdg_surface_try_from_wlr_surface(xdg_popup->parent);
	assert(parent != NULL);
	struct wlr_scene_tree *parent_tree = parent->data;
	xdg_popup->base->data = wlr_scene_xdg_surface_create(parent_tree, xdg_popup->base);

	popup->commit.notify = xdg_popup_commit;
	wl_signal_add(&xdg_popup->base->surface->events.commit, &popup->commit);

	popup->destroy.notify = xdg_popup_destroy;
	wl_signal_add(&xdg_popup->events.destroy, &popup->destroy);
}

/* ---------------------------------------------------------------------------
 * XWayland
 *
 * wlroots ships the X11 window manager (struct wlr_xwayland).  A compositor
 * still has to create it, hand it the seat, and put the X11 surfaces into the
 * scene graph -- otherwise Xwayland runs and X11 clients connect, but no window
 * is ever mapped.
 * ------------------------------------------------------------------------- */

struct polluxdesk_xwayland_view {
	struct wl_list link;
	struct polluxdesk_server *server;
	struct wlr_xwayland_surface *xsurface;
	struct wlr_scene_tree *scene_tree;
	struct wlr_scene_surface *scene_surface;
	struct wlr_scene_rect *titlebar;
	struct wlr_scene_rect *titlebar_line;
	struct wlr_scene_buffer *title_text;
	char *title_text_value;
	int title_text_width;
	int title_text_height;
	int title_text_max_width;
	bool title_text_valid;
	bool title_text_active;
	bool activated;
	bool minimized;
	bool pending_thumb;
	struct timespec thumb_since;
	bool maximized;
	bool fullscreen_restore_maximized;
	struct wlr_box restore_geo;
	struct wlr_box fullscreen_restore_geo;
	int titlebar_button_color_state;
	struct wlr_scene_buffer *titlebar_buttons[3];
	struct wlr_scene_buffer *shadow;
	int shadow_width;
	int shadow_height;
	int shadow_alpha;
	struct wlr_scene_buffer *corners[4];
	int corner_abs_y;
	int corner_shadow_alpha;
	struct wl_listener associate;
	struct wl_listener dissociate;
	struct wl_listener destroy;
	struct wl_listener request_configure;
	struct wl_listener set_geometry;
	struct wl_listener set_title;
	struct wl_listener commit;
	bool commit_attached;
};

static struct polluxdesk_xwayland_view *server_get_xwayland_fullscreen(
		struct polluxdesk_server *server) {
	struct polluxdesk_xwayland_view *view;
	wl_list_for_each(view, &server->xwayland_views, link) {
		if (view->xsurface != NULL && view->xsurface->fullscreen &&
				!view->minimized && view->scene_tree != NULL) {
			return view;
		}
	}
	return NULL;
}

static void xwayland_write_window_state(FILE *file,
		struct polluxdesk_server *server, struct wlr_surface *focused) {
	struct polluxdesk_xwayland_view *view;
	wl_list_for_each(view, &server->xwayland_views, link) {
		if (view->xsurface == NULL || view->xsurface->override_redirect ||
				view->scene_tree == NULL || view->xsurface->surface == NULL) {
			continue;
		}
		char app_id[256];
		char title[512];
		state_sanitize(view->xsurface->class != NULL ?
			view->xsurface->class : "xwayland", app_id, sizeof(app_id));
		state_sanitize(view->xsurface->title != NULL ?
			view->xsurface->title : "", title, sizeof(title));
		/* The Wayland surface belongs to Xwayland itself, so its wl_client
		 * credentials name the compositor.  The X11 window carries the real
		 * client pid (the dock uses it to identify the running program). */
		long pid = view->xsurface->pid;
		if (app_id[0] == 0) {
			snprintf(app_id, sizeof(app_id), "xwayland");
		}
		if (view->pending_thumb) {
			int window_h = view->xsurface->height +
				(view->xsurface->fullscreen ? 0 : POLLUXDESK_TITLEBAR_HEIGHT);
			fprintf(file, "thumb=%lu|%d|%d|%d|%d\n",
				(unsigned long)view, view->scene_tree->node.x,
				view->scene_tree->node.y, view->xsurface->width, window_h);
		}
		fprintf(file, "win=%lu|%s|%s|%d|%d|%d|%d|%ld\n",
			(unsigned long)view, app_id, title,
			view->minimized ? 1 : 0,
			view->xsurface->surface == focused ? 1 : 0,
			view->xsurface->width, view->xsurface->height, pid);
	}
}

static void xwayland_view_update_title_text(struct polluxdesk_xwayland_view *view,
		int width, bool active) {
	const char *title = view->xsurface->title;
	if (view->title_text == NULL || title == NULL || title[0] == '\0') {
		if (view->title_text != NULL) {
			wlr_scene_node_set_enabled(&view->title_text->node, false);
		}
		return;
	}
	int max_width = width - 2 * POLLUXDESK_TITLE_TEXT_SIDE_PADDING;
	if (max_width < 1) {
		wlr_scene_node_set_enabled(&view->title_text->node, false);
		return;
	}
	bool needs_render = !view->title_text_valid ||
		view->title_text_active != active ||
		view->title_text_max_width != max_width ||
		view->title_text_value == NULL ||
		strcmp(view->title_text_value, title) != 0;
	if (needs_render) {
		struct wlr_buffer *buffer = title_text_buffer_create(title, active, max_width);
		char *value = buffer != NULL ? strdup(title) : NULL;
		if (buffer == NULL || value == NULL) {
			if (buffer != NULL) {
				wlr_buffer_drop(buffer);
			}
			wlr_scene_node_set_enabled(&view->title_text->node, false);
			free(value);
			return;
		}
		view->title_text_width = buffer->width;
		view->title_text_height = buffer->height;
		wlr_scene_buffer_set_buffer(view->title_text, buffer);
		wlr_buffer_drop(buffer);
		free(view->title_text_value);
		view->title_text_value = value;
		view->title_text_max_width = max_width;
		view->title_text_valid = true;
		view->title_text_active = active;
	}
	int x = (width - view->title_text_width) / 2;
	if (x < POLLUXDESK_TITLE_TEXT_LEFT_RESERVED) {
		x = POLLUXDESK_TITLE_TEXT_LEFT_RESERVED;
	}
	int y = (POLLUXDESK_TITLEBAR_HEIGHT - view->title_text_height) / 2;
	if (view->xsurface->fullscreen) {
		y += POLLUXDESK_MENU_BAR_HEIGHT;
	}
	wlr_scene_node_set_position(&view->title_text->node, x, y);
	wlr_scene_node_set_enabled(&view->title_text->node, true);
}

static void xwayland_view_update_button_color_state(
		struct polluxdesk_xwayland_view *view) {
	int color_state = view->activated ? 1 : 0;
	if (view->titlebar_button_color_state == color_state) {
		return;
	}
	for (int i = 0; i < 3; ++i) {
		if (view->titlebar_buttons[i] == NULL) {
			continue;
		}
		struct wlr_buffer *buffer = circle_button_buffer_create(
			view->activated ? kButtonColors[i] : kInactiveButtonColor,
			POLLUXDESK_BUTTON_SIZE);
		if (buffer != NULL) {
			wlr_scene_buffer_set_buffer(view->titlebar_buttons[i], buffer);
			wlr_buffer_drop(buffer);
		}
	}
	view->titlebar_button_color_state = color_state;
}

static void xwayland_view_update_shadow(struct polluxdesk_xwayland_view *view,
		int width, int window_h, bool show_shadows) {
	int alpha = view->activated
		? POLLUXDESK_SHADOW_MAX_ALPHA : POLLUXDESK_SHADOW_INACTIVE_ALPHA;
	wlr_scene_node_set_enabled(&view->shadow->node, show_shadows);
	if (!show_shadows) {
		return;
	}
	wlr_scene_node_set_position(&view->shadow->node,
		-POLLUXDESK_SHADOW_BLUR, -POLLUXDESK_SHADOW_BLUR);
	if (view->shadow_width == width && view->shadow_height == window_h &&
			view->shadow_alpha == alpha) {
		return;
	}
	struct wlr_buffer *buffer = shadow_buffer_create(width, window_h, alpha);
	if (buffer != NULL) {
		wlr_scene_buffer_set_buffer(view->shadow, buffer);
		wlr_buffer_drop(buffer);
		view->shadow_width = width;
		view->shadow_height = window_h;
		view->shadow_alpha = alpha;
	}
}

static void xwayland_view_arrange(struct polluxdesk_xwayland_view *view) {
	if (view->scene_tree == NULL || view->scene_surface == NULL) {
		return;
	}
	int width = view->xsurface->width;
	int height = view->xsurface->height;
	if (width < 1 && view->xsurface->surface != NULL) {
		width = view->xsurface->surface->current.width;
	}
	if (height < 1 && view->xsurface->surface != NULL) {
		height = view->xsurface->surface->current.height;
	}
	if (width < 1 || height < 1) {
		return;
	}
	/* X11 override-redirect windows (menus, helper/input surfaces) are not
	 * managed by a window manager and must never get chrome. */
	bool override_redirect = view->xsurface->override_redirect;
	bool is_fullscreen = view->xsurface->fullscreen;
	struct polluxdesk_toplevel *menu_bar = server_get_menu_bar(view->server);
	bool fullscreen_chrome = view->server->fullscreen_chrome_visible ||
		(menu_bar != NULL && menu_bar->menu_open);
	bool show_titlebar = !override_redirect &&
		(!is_fullscreen || fullscreen_chrome);
	int titlebar_height = (!override_redirect && !is_fullscreen)
		? POLLUXDESK_TITLEBAR_HEIGHT : 0;
	int chrome_y = is_fullscreen ? POLLUXDESK_MENU_BAR_HEIGHT : 0;
	xwayland_view_update_button_color_state(view);
	wlr_scene_node_set_position(&view->scene_surface->buffer->node, 0,
		titlebar_height);
	wlr_scene_node_set_position(&view->titlebar->node, 0, chrome_y);
	wlr_scene_node_set_enabled(&view->titlebar->node, show_titlebar);
	wlr_scene_node_set_enabled(&view->titlebar_line->node, show_titlebar);
	if (show_titlebar) {
		wlr_scene_rect_set_size(view->titlebar, width,
			POLLUXDESK_TITLEBAR_HEIGHT);
		wlr_scene_rect_set_size(view->titlebar_line, width, 1);
		wlr_scene_node_set_position(&view->titlebar_line->node, 0,
			chrome_y + POLLUXDESK_TITLEBAR_HEIGHT - 1);
		for (int i = 0; i < 3; ++i) {
			if (view->titlebar_buttons[i] == NULL) {
				continue;
			}
			int button_x = POLLUXDESK_TITLEBAR_INSET + i * POLLUXDESK_BUTTON_SPACING;
			int button_y = chrome_y +
				(POLLUXDESK_TITLEBAR_HEIGHT - POLLUXDESK_BUTTON_SIZE) / 2;
			wlr_scene_node_set_position(&view->titlebar_buttons[i]->node,
				button_x, button_y);
			wlr_scene_node_set_enabled(&view->titlebar_buttons[i]->node, true);
		}
		xwayland_view_update_title_text(view, width, view->activated);
	} else {
		for (int i = 0; i < 3; ++i) {
			if (view->titlebar_buttons[i] != NULL) {
				wlr_scene_node_set_enabled(&view->titlebar_buttons[i]->node, false);
			}
		}
		if (view->title_text != NULL) {
			wlr_scene_node_set_enabled(&view->title_text->node, false);
		}
	}

	int window_h = height + titlebar_height;
	xwayland_view_update_shadow(view, width, window_h, titlebar_height > 0);

	/* Rounded window corners: same wallpaper-masked quarter-circle buffers
	 * the xdg toplevels use, under the shadow gradient of this window. */
	const int r = POLLUXDESK_WINDOW_RADIUS;
	bool show_corners = titlebar_height > 0 &&
		width > r * 2 && window_h > r * 2;
	int corner_abs_y = -1;
	if (show_corners) {
		corner_abs_y = view->scene_tree->node.y;
	}
	for (int i = 0; i < 4; ++i) {
		if (view->corners[i] != NULL) {
			wlr_scene_node_set_enabled(&view->corners[i]->node, show_corners);
		}
	}
	int corner_shadow_alpha = view->activated
		? POLLUXDESK_SHADOW_MAX_ALPHA : POLLUXDESK_SHADOW_INACTIVE_ALPHA;
	if (show_corners && (view->corner_abs_y != corner_abs_y ||
			view->corner_shadow_alpha != corner_shadow_alpha)) {
		const int cx[4] = { 0, width - r, 0, width - r };
		const int cy[4] = { 0, 0, window_h - r, window_h - r };
		for (int i = 0; i < 4; ++i) {
			struct wlr_buffer *buffer = corner_mask_buffer_create(
				view->server, r, i,
				view->scene_tree->node.y + cy[i], corner_shadow_alpha);
			if (buffer != NULL) {
				wlr_scene_buffer_set_buffer(view->corners[i], buffer);
				wlr_buffer_drop(buffer);
			}
			wlr_scene_node_set_position(&view->corners[i]->node, cx[i], cy[i]);
		}
		view->corner_abs_y = corner_abs_y;
		view->corner_shadow_alpha = corner_shadow_alpha;
	} else if (show_corners) {
		const int cx[4] = { 0, width - r, 0, width - r };
		const int cy[4] = { 0, 0, window_h - r, window_h - r };
		for (int i = 0; i < 4; ++i) {
			wlr_scene_node_set_position(&view->corners[i]->node, cx[i], cy[i]);
		}
	}
}

static void xwayland_view_commit(struct wl_listener *listener, void *data) {
	struct polluxdesk_xwayland_view *view =
		wl_container_of(listener, view, commit);
	(void)data;
	if (view->scene_tree != NULL) {
		xwayland_view_arrange(view);
	}
}

static void xwayland_view_set_title(struct wl_listener *listener, void *data) {
	struct polluxdesk_xwayland_view *view =
		wl_container_of(listener, view, set_title);
	(void)data;
	if (view->scene_tree != NULL) {
		xwayland_view_arrange(view);
	}
}

static void xwayland_view_clear_scene(struct polluxdesk_xwayland_view *view) {
	if (view->commit_attached) {
		wl_list_remove(&view->commit.link);
		wl_list_init(&view->commit.link);
		view->commit_attached = false;
	}
	if (view->scene_tree != NULL) {
		wlr_scene_node_destroy(&view->scene_tree->node);
	}
	view->scene_tree = NULL;
	view->scene_surface = NULL;
	view->titlebar = NULL;
	view->titlebar_line = NULL;
	view->title_text = NULL;
	for (int i = 0; i < 3; ++i) {
		view->titlebar_buttons[i] = NULL;
	}
	view->shadow = NULL;
	for (int i = 0; i < 4; ++i) {
		view->corners[i] = NULL;
	}
	view->shadow_width = 0;
	view->shadow_height = 0;
	view->shadow_alpha = 0;
	view->corner_abs_y = -1;
	view->corner_shadow_alpha = -1;
	free(view->title_text_value);
	view->title_text_value = NULL;
	view->title_text_width = 0;
	view->title_text_height = 0;
	view->title_text_max_width = 0;
	view->title_text_valid = false;
	view->title_text_active = false;
	view->titlebar_button_color_state = -1;
	view->activated = false;
	view->pending_thumb = false;
}

static void xwayland_view_associate(struct wl_listener *listener, void *data) {
	struct polluxdesk_xwayland_view *view =
		wl_container_of(listener, view, associate);

	if (view->scene_tree != NULL) {
		return;
	}
	view->scene_tree = wlr_scene_tree_create(&view->server->scene->tree);
	if (view->scene_tree == NULL) {
		return;
	}
	wlr_scene_node_set_position(&view->scene_tree->node,
		view->xsurface->x, view->xsurface->y);
	view->shadow = wlr_scene_buffer_create(view->scene_tree, NULL);
	wlr_scene_node_set_enabled(&view->shadow->node, false);
	view->scene_surface = wlr_scene_surface_create(view->scene_tree,
		view->xsurface->surface);
	if (view->scene_surface == NULL) {
		wlr_scene_node_destroy(&view->scene_tree->node);
		view->scene_tree = NULL;
		return;
	}
	view->titlebar = wlr_scene_rect_create(view->scene_tree, 1, 1, kTitlebarColor);
	view->titlebar_line = wlr_scene_rect_create(view->scene_tree, 1, 1,
		kTitlebarLineColor);
	view->title_text = wlr_scene_buffer_create(view->scene_tree, NULL);
	wlr_scene_node_set_enabled(&view->title_text->node, false);
	for (int i = 0; i < 3; ++i) {
		view->titlebar_buttons[i] =
			wlr_scene_buffer_create(view->scene_tree, NULL);
		struct wlr_buffer *buffer = circle_button_buffer_create(
			kButtonColors[i], POLLUXDESK_BUTTON_SIZE);
		if (buffer != NULL) {
			wlr_scene_buffer_set_buffer(view->titlebar_buttons[i], buffer);
			wlr_buffer_drop(buffer);
		}
		wlr_scene_node_set_enabled(&view->titlebar_buttons[i]->node, false);
	}
	for (int i = 0; i < 4; ++i) {
		view->corners[i] = wlr_scene_buffer_create(view->scene_tree, NULL);
		wlr_scene_node_set_enabled(&view->corners[i]->node, false);
	}
	view->titlebar_button_color_state = -1;
	view->commit.notify = xwayland_view_commit;
	wl_signal_add(&view->xsurface->surface->events.commit, &view->commit);
	view->commit_attached = true;
	if (!view->xsurface->override_redirect) {
	/* Fit the initial window inside the PolluxDesk workarea: below the menu bar
	 * (its own titlebar must not be hidden behind it) and above the dock. */
	struct wlr_box workarea;
	server_get_workarea_box(view->server, &workarea);
	int outer_width = view->xsurface->width;
	int outer_height = view->xsurface->height;
	if (outer_width > workarea.width) {
		outer_width = workarea.width;
	}
	if (outer_height > workarea.height) {
		outer_height = workarea.height;
	}
	if (outer_width < 1) {
		outer_width = 1;
	}
	if (outer_height <= POLLUXDESK_TITLEBAR_HEIGHT) {
		outer_height = POLLUXDESK_TITLEBAR_HEIGHT + 1;
	}
	int x = workarea.x + (workarea.width - outer_width) / 2;
	int y = workarea.y + (workarea.height - outer_height) / 2;
	wlr_scene_node_set_position(&view->scene_tree->node, x, y);
	wlr_xwayland_surface_configure(view->xsurface, x, y, outer_width,
		outer_height - POLLUXDESK_TITLEBAR_HEIGHT);
	}
	xwayland_view_arrange(view);
	focus_xwayland_view(view);
}

static void xwayland_view_dissociate(struct wl_listener *listener, void *data) {
	struct polluxdesk_xwayland_view *view =
		wl_container_of(listener, view, dissociate);
	xwayland_view_clear_scene(view);
}

static void xwayland_view_destroy(struct wl_listener *listener, void *data) {
	struct polluxdesk_xwayland_view *view =
		wl_container_of(listener, view, destroy);

	xwayland_view_clear_scene(view);
	wl_list_remove(&view->link);
	wl_list_remove(&view->associate.link);
	wl_list_remove(&view->dissociate.link);
	wl_list_remove(&view->request_configure.link);
	wl_list_remove(&view->set_geometry.link);
	wl_list_remove(&view->set_title.link);
	wl_list_remove(&view->destroy.link);
	free(view);
}

static void xwayland_view_request_configure(struct wl_listener *listener,
		void *data) {
	struct polluxdesk_xwayland_view *view =
		wl_container_of(listener, view, request_configure);
	struct wlr_xwayland_surface_configure_event *event = data;

	wlr_xwayland_surface_configure(view->xsurface, event->x, event->y,
		event->width, event->height);
	if (view->scene_tree != NULL) {
		wlr_scene_node_set_position(&view->scene_tree->node,
			event->x, event->y);
		xwayland_view_arrange(view);
	}
}

static void xwayland_view_set_geometry(struct wl_listener *listener,
		void *data) {
	struct polluxdesk_xwayland_view *view =
		wl_container_of(listener, view, set_geometry);

	if (view->scene_tree != NULL) {
		wlr_scene_node_set_position(&view->scene_tree->node,
			view->xsurface->x, view->xsurface->y);
		xwayland_view_arrange(view);
	}
}

static struct polluxdesk_xwayland_view *xwayland_view_from_node(
		struct polluxdesk_server *server, struct wlr_scene_node *node) {
	if (node == NULL) {
		return NULL;
	}
	struct polluxdesk_xwayland_view *view;
	wl_list_for_each(view, &server->xwayland_views, link) {
		if (view->scene_tree == NULL) {
			continue;
		}
		for (struct wlr_scene_node *n = node; n != NULL;
				n = n->parent != NULL ? &n->parent->node : NULL) {
			if (n == &view->scene_tree->node) {
				return view;
			}
		}
	}
	return NULL;
}

static struct wlr_scene_node *xwayland_scene_node_at(
		struct polluxdesk_server *server, double lx, double ly,
		double *sx, double *sy) {
	struct polluxdesk_xwayland_view *view;
	wl_list_for_each(view, &server->xwayland_views, link) {
		if (view->scene_tree == NULL || view->xsurface == NULL ||
				view->xsurface->override_redirect) {
			continue;
		}
		double vx = 0, vy = 0;
		struct wlr_scene_node *node = wlr_scene_node_at(
			&view->scene_tree->node, lx, ly, &vx, &vy);
		if (node == NULL) {
			continue;
		}
		if (node == &view->shadow->node) {
			continue;
		}
		bool corner = false;
		for (int i = 0; i < 4; ++i) {
			if (node == &view->corners[i]->node) {
				corner = true;
				break;
			}
		}
		if (corner) {
			continue;
		}
		if (sx != NULL) {
			*sx = vx;
		}
		if (sy != NULL) {
			*sy = vy;
		}
		return node;
	}
	return NULL;
}

static bool xwayland_surface_is_focused(struct polluxdesk_server *server) {
	if (server->seat == NULL) {
		return false;
	}
	struct wlr_surface *focus =
		server->seat->keyboard_state.focused_surface;
	if (focus == NULL) {
		return false;
	}
	struct polluxdesk_xwayland_view *view;
	wl_list_for_each(view, &server->xwayland_views, link) {
		if (view->xsurface != NULL &&
				view->xsurface->surface == focus) {
			return true;
		}
	}
	return false;
}

static void xwayland_view_deactivate_surface(struct wlr_surface *surface) {
	if (surface == NULL) {
		return;
	}
	struct wlr_xwayland_surface *xsurface =
		wlr_xwayland_surface_try_from_wlr_surface(surface);
	if (xsurface == NULL || xsurface->data == NULL) {
		return;
	}
	struct polluxdesk_xwayland_view *view = xsurface->data;
	if (!view->activated) {
		return;
	}
	view->activated = false;
	wlr_xwayland_surface_activate(xsurface, false);
	if (view->scene_tree != NULL) {
		xwayland_view_arrange(view);
	}
}

static void focus_xwayland_view(struct polluxdesk_xwayland_view *view) {
	if (view == NULL || view->xsurface == NULL) {
		return;
	}
	struct polluxdesk_server *server = view->server;
	if (server->window_menu_open) {
		window_menu_close(server);
	}
	if (view->minimized) {
		view->minimized = false;
		view->pending_thumb = false;
		if (view->scene_tree != NULL) {
			wlr_scene_node_set_enabled(&view->scene_tree->node, true);
		}
		wlr_xwayland_surface_set_minimized(view->xsurface, false);
	}
	struct wlr_seat *seat = server->seat;
	struct wlr_surface *prev_surface = seat->keyboard_state.focused_surface;
	if (prev_surface != NULL && prev_surface != view->xsurface->surface) {
		struct wlr_xdg_toplevel *prev_toplevel =
			wlr_xdg_toplevel_try_from_wlr_surface(prev_surface);
		if (prev_toplevel != NULL) {
			wlr_xdg_toplevel_set_activated(prev_toplevel, false);
			if (prev_toplevel->base != NULL && prev_toplevel->base->data != NULL) {
				struct wlr_scene_tree *tree = prev_toplevel->base->data;
				struct polluxdesk_toplevel *previous = tree->node.data;
				if (previous != NULL) {
					previous->activated = false;
					arrange_toplevel(previous);
				}
			}
		} else {
			xwayland_view_deactivate_surface(prev_surface);
		}
	}
	wl_list_remove(&view->link);
	wl_list_insert(&server->xwayland_views, &view->link);
	wlr_scene_node_raise_to_top(&view->scene_tree->node);
	view->activated = true;
	wlr_xwayland_surface_activate(view->xsurface, true);
	xwayland_view_arrange(view);
	struct wlr_keyboard *keyboard = wlr_seat_get_keyboard(seat);
	if (keyboard != NULL) {
		wlr_seat_keyboard_notify_enter(seat, view->xsurface->surface,
			keyboard->keycodes, keyboard->num_keycodes, &keyboard->modifiers);
	}
	ime_sync_focus(server);
	server_raise_shell_layers(server);
	write_window_state(server);
}

static void xwayland_raise_focused_view(struct polluxdesk_server *server) {
	if (server->seat == NULL) {
		return;
	}
	struct wlr_surface *focus = server->seat->keyboard_state.focused_surface;
	if (focus == NULL) {
		return;
	}
	struct wlr_xwayland_surface *xsurface =
		wlr_xwayland_surface_try_from_wlr_surface(focus);
	if (xsurface == NULL || xsurface->data == NULL) {
		return;
	}
	struct polluxdesk_xwayland_view *view = xsurface->data;
	if (view->scene_tree != NULL) {
		wlr_scene_node_raise_to_top(&view->scene_tree->node);
	}
}

static void xwayland_view_toggle_fullscreen(struct polluxdesk_xwayland_view *view) {
	if (view == NULL || view->xsurface == NULL) {
		return;
	}
	struct polluxdesk_server *server = view->server;
	if (!view->xsurface->fullscreen) {
		view->fullscreen_restore_maximized = view->maximized;
		view->fullscreen_restore_geo.x = view->scene_tree->node.x;
		view->fullscreen_restore_geo.y = view->scene_tree->node.y;
		view->fullscreen_restore_geo.width = view->xsurface->width;
		view->fullscreen_restore_geo.height = view->xsurface->height;
		view->maximized = false;
		server->fullscreen_chrome_visible = false;
		wlr_xwayland_surface_set_maximized(view->xsurface, false, false);
		struct wlr_box output_box;
		server_get_output_box(server, &output_box);
		wlr_scene_node_set_position(&view->scene_tree->node,
			output_box.x, output_box.y);
		wlr_xwayland_surface_configure(view->xsurface,
			output_box.x, output_box.y, output_box.width,
			output_box.height);
		wlr_xwayland_surface_set_fullscreen(view->xsurface, true);
	} else {
		wlr_xwayland_surface_set_fullscreen(view->xsurface, false);
		server->fullscreen_chrome_visible = false;
		if (view->fullscreen_restore_maximized) {
			struct wlr_box workarea;
			server_get_workarea_box(server, &workarea);
			wlr_scene_node_set_position(&view->scene_tree->node,
				workarea.x, workarea.y);
			wlr_xwayland_surface_configure(view->xsurface,
				workarea.x, workarea.y, workarea.width,
				workarea.height - POLLUXDESK_TITLEBAR_HEIGHT);
			wlr_xwayland_surface_set_maximized(view->xsurface, true, true);
			view->maximized = true;
		} else {
			wlr_scene_node_set_position(&view->scene_tree->node,
				view->fullscreen_restore_geo.x,
				view->fullscreen_restore_geo.y);
			wlr_xwayland_surface_configure(view->xsurface,
				view->fullscreen_restore_geo.x,
				view->fullscreen_restore_geo.y,
				view->fullscreen_restore_geo.width,
				view->fullscreen_restore_geo.height);
			view->maximized = false;
		}
	}
	xwayland_view_arrange(view);
	server_raise_shell_layers(server);
	write_window_state(server);
}

static void xwayland_view_toggle_maximize(struct polluxdesk_xwayland_view *view) {
	if (view == NULL || view->xsurface == NULL) {
		return;
	}
	struct polluxdesk_server *server = view->server;
	if (view->xsurface->fullscreen) {
		xwayland_view_toggle_fullscreen(view);
		return;
	}
	if (!view->maximized) {
		view->restore_geo.x = view->scene_tree->node.x;
		view->restore_geo.y = view->scene_tree->node.y;
		view->restore_geo.width = view->xsurface->width;
		view->restore_geo.height = view->xsurface->height;
		struct wlr_box workarea;
		server_get_workarea_box(server, &workarea);
		wlr_scene_node_set_position(&view->scene_tree->node,
			workarea.x, workarea.y);
		wlr_xwayland_surface_configure(view->xsurface,
			workarea.x, workarea.y, workarea.width,
			workarea.height - POLLUXDESK_TITLEBAR_HEIGHT);
		wlr_xwayland_surface_set_maximized(view->xsurface, true, true);
		view->maximized = true;
	} else {
		wlr_scene_node_set_position(&view->scene_tree->node,
			view->restore_geo.x, view->restore_geo.y);
		wlr_xwayland_surface_configure(view->xsurface,
			view->restore_geo.x, view->restore_geo.y,
			view->restore_geo.width, view->restore_geo.height);
		wlr_xwayland_surface_set_maximized(view->xsurface, false, false);
		view->maximized = false;
	}
	xwayland_view_arrange(view);
	server_raise_shell_layers(server);
	write_window_state(server);
}

static void xwayland_view_minimize(struct polluxdesk_xwayland_view *view) {
	if (view == NULL || view->xsurface == NULL || view->minimized) {
		return;
	}
	struct polluxdesk_server *server = view->server;
	view->minimized = true;
	view->activated = false;
	wlr_xwayland_surface_activate(view->xsurface, false);
	wlr_xwayland_surface_set_minimized(view->xsurface, true);
	/* Keep the window visible for one grab: the shell screenshots the
	 * rectangle from the composited output and answers thumb-ready. */
	view->pending_thumb = true;
	clock_gettime(CLOCK_MONOTONIC, &view->thumb_since);
	xwayland_view_arrange(view);
	server_raise_shell_layers(server);
	write_window_state(server);
}

static bool xwayland_restore_minimized(struct polluxdesk_server *server,
		unsigned long id) {
	struct polluxdesk_xwayland_view *view;
	wl_list_for_each(view, &server->xwayland_views, link) {
		if ((unsigned long)view != id) {
			continue;
		}
		focus_xwayland_view(view);
		return true;
	}
	return false;
}

static bool xwayland_finish_pending_thumb(struct polluxdesk_server *server,
		unsigned long id) {
	struct polluxdesk_xwayland_view *view;
	wl_list_for_each(view, &server->xwayland_views, link) {
		if ((unsigned long)view != id || !view->pending_thumb) {
			continue;
		}
		view->pending_thumb = false;
		wlr_scene_node_set_enabled(&view->scene_tree->node, false);
		struct wlr_seat *seat = server->seat;
		if (seat != NULL &&
				seat->keyboard_state.focused_surface == view->xsurface->surface) {
			wlr_seat_keyboard_notify_clear_focus(seat);
			ime_sync_focus(server);
		}
		return true;
	}
	return false;
}

static void xwayland_finish_stale_thumbnails(struct polluxdesk_server *server,
		const struct timespec *now) {
	bool changed = false;
	struct polluxdesk_xwayland_view *view;
	wl_list_for_each(view, &server->xwayland_views, link) {
		if (!view->pending_thumb ||
				now->tv_sec - view->thumb_since.tv_sec < 2) {
			continue;
		}
		view->pending_thumb = false;
		wlr_scene_node_set_enabled(&view->scene_tree->node, false);
		struct wlr_seat *seat = server->seat;
		if (seat != NULL &&
				seat->keyboard_state.focused_surface == view->xsurface->surface) {
			wlr_seat_keyboard_notify_clear_focus(seat);
			ime_sync_focus(server);
		}
		changed = true;
	}
	if (changed) {
		write_window_state(server);
	}
}

static bool xwayland_view_handle_titlebar_press(
		struct polluxdesk_server *server, struct wlr_scene_node *node) {
	struct polluxdesk_xwayland_view *view = xwayland_view_from_node(server, node);
	if (view == NULL) {
		return false;
	}
	if (node == &view->titlebar->node || node == &view->title_text->node) {
		focus_xwayland_view(view);
		server->xwayland_dragging = view;
		server->xwayland_drag_dx = server->cursor->x - view->scene_tree->node.x;
		server->xwayland_drag_dy = server->cursor->y - view->scene_tree->node.y;
		return true;
	}
	for (int i = 0; i < 3; ++i) {
		if (view->titlebar_buttons[i] != NULL &&
				node == &view->titlebar_buttons[i]->node) {
			focus_xwayland_view(view);
			if (i == POLLUXDESK_BUTTON_CLOSE) {
				wlr_xwayland_surface_close(view->xsurface);
			} else if (i == POLLUXDESK_BUTTON_MINIMIZE) {
				xwayland_view_minimize(view);
			} else if (i == POLLUXDESK_BUTTON_FULLSCREEN) {
				xwayland_view_toggle_fullscreen(view);
			}
			return true;
		}
	}
	return false;
}

static bool xwayland_view_drag_motion(struct polluxdesk_server *server) {
	struct polluxdesk_xwayland_view *view = server->xwayland_dragging;
	if (view == NULL || view->scene_tree == NULL) {
		return false;
	}
	int x = (int)(server->cursor->x - server->xwayland_drag_dx);
	int y = (int)(server->cursor->y - server->xwayland_drag_dy);
	wlr_scene_node_set_position(&view->scene_tree->node, x, y);
	return true;
}

static void xwayland_view_end_drag(struct polluxdesk_server *server) {
	struct polluxdesk_xwayland_view *view = server->xwayland_dragging;
	if (view == NULL) {
		return;
	}
	server->xwayland_dragging = NULL;
	if (view->scene_tree != NULL) {
		wlr_xwayland_surface_configure(view->xsurface,
			view->scene_tree->node.x, view->scene_tree->node.y,
			view->xsurface->width, view->xsurface->height);
	}
}

static void server_new_xwayland_surface(struct wl_listener *listener,
		void *data) {
	struct polluxdesk_server *server =
		wl_container_of(listener, server, new_xwayland_surface);
	struct wlr_xwayland_surface *xsurface = data;

	struct polluxdesk_xwayland_view *view = calloc(1, sizeof(*view));
	if (view == NULL) {
		return;
	}
	view->server = server;
	view->xsurface = xsurface;
	xsurface->data = view;

	view->associate.notify = xwayland_view_associate;
	wl_signal_add(&xsurface->events.associate, &view->associate);
	view->dissociate.notify = xwayland_view_dissociate;
	wl_signal_add(&xsurface->events.dissociate, &view->dissociate);
	view->request_configure.notify = xwayland_view_request_configure;
	wl_signal_add(&xsurface->events.request_configure,
		&view->request_configure);
	view->set_geometry.notify = xwayland_view_set_geometry;
	wl_signal_add(&xsurface->events.set_geometry, &view->set_geometry);
	view->destroy.notify = xwayland_view_destroy;
	wl_signal_add(&xsurface->events.destroy, &view->destroy);
	view->set_title.notify = xwayland_view_set_title;
	wl_signal_add(&xsurface->events.set_title, &view->set_title);
	wl_list_insert(&server->xwayland_views, &view->link);
}

static void server_xwayland_ready(struct wl_listener *listener, void *data) {
	struct polluxdesk_server *server =
		wl_container_of(listener, server, xwayland_ready);

	if (server->xwayland != NULL && server->xwayland->display_name != NULL) {
		/* Let every child started from now on (Alt+Space, the dock,
		 * app launches) find the X server. */
		setenv("DISPLAY", server->xwayland->display_name, true);
	}
}

/* A compositor that segfaults takes the whole session with it. The greeter
 * restarts it (so the screen does not stay black), but the cause is only in
 * this process: write the stack to the log before dying. The greeter rotates
 * that log, so the trace survives the restart. */
static void compositor_fatal_signal(int signal_number) {
	void *frames[64];
	int count = backtrace(frames, 64);
	dprintf(STDERR_FILENO,
		"\n*** polluxdesk-compositor: fatal signal %d, backtrace:\n",
		signal_number);
	backtrace_symbols_fd(frames, count, STDERR_FILENO);
	signal(signal_number, SIG_DFL);
	raise(signal_number);
}

/* Test hook: headless verification runs need the real screen's size instead
 * of the backend's 1280x720 default (the login page is laid out for
 * 1920x1080, and 720p clips its lower part). Accepts "WxH". */
static void apply_test_output_size(struct polluxdesk_server *server) {
	const char *spec = getenv("POLLUX_TEST_OUTPUT");
	if (spec == NULL || spec[0] == '\0') {
		return;
	}
	int width = 0;
	int height = 0;
	if (sscanf(spec, "%dx%d", &width, &height) != 2 ||
			width < 1 || height < 1) {
		wlr_log(WLR_ERROR, "POLLUX_TEST_OUTPUT: expected WxH, got '%s'", spec);
		return;
	}
	struct polluxdesk_output *output;
	wl_list_for_each(output, &server->outputs, link) {
		struct wlr_output_state state;
		wlr_output_state_init(&state);
		wlr_output_state_set_custom_mode(&state, width, height, 0);
		if (!wlr_output_commit_state(output->wlr_output, &state)) {
			wlr_log(WLR_ERROR,
				"POLLUX_TEST_OUTPUT: failed to set %dx%d on %s",
				width, height, output->wlr_output->name);
		} else {
			wlr_log(WLR_INFO, "POLLUX_TEST_OUTPUT: %s is now %dx%d",
				output->wlr_output->name, width, height);
		}
		wlr_output_state_finish(&state);
	}
}

int main(int argc, char *argv[]) {
	wlr_log_init(WLR_DEBUG, NULL);
	signal(SIGSEGV, compositor_fatal_signal);
	signal(SIGBUS, compositor_fatal_signal);
	signal(SIGABRT, compositor_fatal_signal);
	desktop_ready_marker_set(false);
	signal(SIGUSR1, settings_signal_handler);
	/* Alt+Space spawns Spotlight and the startup command is forked too; no
	 * child is ever waited on, so without this every invocation leaves a
	 * zombie behind. */
	signal(SIGCHLD, SIG_IGN);
	char *startup_cmd = NULL;

	/* The session scripts start the compositor by absolute path; remember its
	 * directory so Alt+Space can find polluxdesk_spotlight beside it. */
	{
		char resolved[1024];
		if (realpath(argv[0], resolved) != NULL) {
			char *slash = strrchr(resolved, '/');
			if (slash != NULL) {
				*slash = '\0';
				snprintf(g_bindir, sizeof(g_bindir), "%s", resolved);
			}
		}
	}

	int c;
	while ((c = getopt(argc, argv, "s:h")) != -1) {
		switch (c) {
		case 's':
			startup_cmd = optarg;
			break;
		default:
			printf("Usage: %s [-s startup command]\n", argv[0]);
			return 0;
		}
	}
	if (optind < argc) {
		printf("Usage: %s [-s startup command]\n", argv[0]);
		return 0;
	}

	struct polluxdesk_server server = {0};
	server.hovered_titlebar_button = -1;
	server.last_activity = power_now_seconds();
	server.display_sleep_battery_min = 5;
	server.display_sleep_ac_min = 10;
	server.sleep_battery_min = 15;
	server.sleep_ac_min = 0;
	/* The Wayland display is managed by libwayland. It handles accepting
	 * clients from the Unix socket, managing Wayland globals, and so on. */
	login_ready_marker_set(false);
	server.wl_display = wl_display_create();
	/* The backend is a wlroots feature which abstracts the underlying input and
	 * output hardware. The autocreate option will choose the most suitable
	 * backend based on the current environment, such as opening an X11 window
	 * if an X11 server is running. */
	server.backend = wlr_backend_autocreate(wl_display_get_event_loop(server.wl_display), NULL);
	if (server.backend == NULL) {
		wlr_log(WLR_ERROR, "failed to create wlr_backend");
		return 1;
	}

	/* Autocreates a renderer, either Pixman, GLES2 or Vulkan for us. The user
	 * can also specify a renderer using the WLR_RENDERER env var.
	 * The renderer is responsible for defining the various pixel formats it
	 * supports for shared memory, this configures that for clients. */
	server.renderer = wlr_renderer_autocreate(server.backend);
	if (server.renderer == NULL) {
		wlr_log(WLR_ERROR, "failed to create wlr_renderer");
		return 1;
	}

	wlr_renderer_init_wl_display(server.renderer, server.wl_display);

	/* Autocreates an allocator for us.
	 * The allocator is the bridge between the renderer and the backend. It
	 * handles the buffer creation, allowing wlroots to render onto the
	 * screen */
	server.allocator = wlr_allocator_autocreate(server.backend,
		server.renderer);
	if (server.allocator == NULL) {
		wlr_log(WLR_ERROR, "failed to create wlr_allocator");
		return 1;
	}

	/* This creates some hands-off wlroots interfaces. The compositor is
	 * necessary for clients to allocate surfaces, the subcompositor allows to
	 * assign the role of subsurfaces to surfaces and the data device manager
	 * handles the clipboard. Each of these wlroots interfaces has room for you
	 * to dig your fingers in and play with their behavior if you want. Note that
	 * the clients cannot set the selection directly without compositor approval,
	 * see the handling of the request_set_selection event below.*/
	server.compositor = wlr_compositor_create(server.wl_display, 5, server.renderer);
	wlr_subcompositor_create(server.wl_display);
	/* Expose wp_viewporter. Wine's native Wayland driver requires it for
	 * surface scaling/cropping; the wlroots scene graph already consumes the
	 * viewport source box. */
	wlr_viewporter_create(server.wl_display);
	wlr_data_device_manager_create(server.wl_display);
	/* PRIMARY selection is a separate protocol: exposing it is what makes
	 * select-then-middle-click paste work, and what lets terminals such as
	 * wayst publish the mouse selection when the window loses focus. */
	wlr_primary_selection_v1_device_manager_create(server.wl_display);

	/* Creates an output layout, which a wlroots utility for working with an
	 * arrangement of screens in a physical layout. */
	server.output_layout = wlr_output_layout_create(server.wl_display);

	/* Configure a listener to be notified when new outputs are available on the
	 * backend. */
	wl_list_init(&server.outputs);
	server.new_output.notify = server_new_output;
	wl_signal_add(&server.backend->events.new_output, &server.new_output);

	/* Create a scene graph. This is a wlroots abstraction that handles all
	 * rendering and damage tracking. All the compositor author needs to do
	 * is add things that should be rendered to the scene graph at the proper
	 * positions and then call wlr_scene_output_commit() to render a frame if
	 * necessary.
	 */
	server.scene = wlr_scene_create();
	server.scene_layout = wlr_scene_attach_output_layout(server.scene, server.output_layout);
	server.spot_fix_tree = wlr_scene_tree_create(&server.scene->tree);
	if (server.spot_fix_tree != NULL) {
		server.spot_fix_buffer = wlr_scene_buffer_create(
			server.spot_fix_tree, NULL);
		if (server.spot_fix_buffer != NULL) {
			wlr_scene_node_set_enabled(&server.spot_fix_buffer->node,
				false);
		}
	}


	/* Set up xdg-shell version 3. The xdg-shell is a Wayland protocol which is
	 * used for application windows. For more detail on shells, refer to
	 * https://drewdevault.com/2018/07/29/Wayland-shells.html.
	 */
	wl_list_init(&server.toplevels);
	wl_list_init(&server.xwayland_views);
	server.xdg_shell = wlr_xdg_shell_create(server.wl_display, 3);
	server.new_xdg_toplevel.notify = server_new_xdg_toplevel;
	wl_signal_add(&server.xdg_shell->events.new_toplevel, &server.new_xdg_toplevel);
	server.new_xdg_popup.notify = server_new_xdg_popup;
	wl_signal_add(&server.xdg_shell->events.new_popup, &server.new_xdg_popup);

	/* Tell clients the compositor draws the window chrome (macOS/Windows
	 * style). This is the protocol-level enforcement of the separated
	 * titlebar/content model. */
	server.xdg_decoration_manager = wlr_xdg_decoration_manager_v1_create(server.wl_display);
	server.new_xdg_decoration.notify = server_new_xdg_decoration;
	wl_signal_add(&server.xdg_decoration_manager->events.new_toplevel_decoration,
		&server.new_xdg_decoration);

	/* Input method: text fields in GTK/Qt/Chromium windows hand their keys to
	 * the compositor through these two objects. */
	wl_list_init(&server.text_inputs);
	server.text_input_manager = wlr_text_input_manager_v3_create(server.wl_display);
	server.new_text_input.notify = server_new_text_input;
	wl_signal_add(&server.text_input_manager->events.new_text_input,
		&server.new_text_input);

	/* Screenshots (grim) for testing/debugging. */
	server.screencopy_manager = wlr_screencopy_manager_v1_create(server.wl_display);
	server.xdg_output_manager =
		wlr_xdg_output_manager_v1_create(server.wl_display, server.output_layout);

	/* Shared-memory client buffers. */
	wlr_shm_create_with_renderer(server.wl_display, 1, server.renderer);

	/*
	 * Creates a cursor, which is a wlroots utility for tracking the cursor
	 * image shown on screen.
	 */
	server.cursor = wlr_cursor_create();
	wlr_cursor_attach_output_layout(server.cursor, server.output_layout);

	/* Creates an xcursor manager, another wlroots utility which loads up
	 * Xcursor themes to source cursor images from and makes sure that cursor
	 * images are available at all scale factors on the screen (necessary for
	 * HiDPI support). */
	server.cursor_mgr = wlr_xcursor_manager_create(NULL, 24);
	/* Make sure a default cursor image exists immediately, even before the
	 * first pointer motion (fixes an invisible mouse on some backends). */
	wlr_cursor_set_xcursor(server.cursor, server.cursor_mgr, "default");

	/* Custom resize cursors: white badge + bold double-arrow, much more
	 * visible than the (often missing) X cursor theme entries. */
	server.resize_cursor_h =
		resize_cursor_buffer_create(POLLUXDESK_RESIZE_CURSOR_H);
	server.resize_cursor_v =
		resize_cursor_buffer_create(POLLUXDESK_RESIZE_CURSOR_V);
	server.resize_cursor_nwse =
		resize_cursor_buffer_create(POLLUXDESK_RESIZE_CURSOR_NWSE);
	server.resize_cursor_nesw =
		resize_cursor_buffer_create(POLLUXDESK_RESIZE_CURSOR_NESW);

	/*
	 * wlr_cursor *only* displays an image on screen. It does not move around
	 * when the pointer moves. However, we can attach input devices to it, and
	 * it will generate aggregate events for all of them. In these events, we
	 * can choose how we want to process them, forwarding them to clients and
	 * moving the cursor around. More detail on this process is described in
	 * https://drewdevault.com/2018/07/17/Input-handling-in-wlroots.html.
	 *
	 * And more comments are sprinkled throughout the notify functions above.
	 */
	server.cursor_mode = POLLUXDESK_CURSOR_PASSTHROUGH;
	server.cursor_motion.notify = server_cursor_motion;
	wl_signal_add(&server.cursor->events.motion, &server.cursor_motion);
	server.cursor_motion_absolute.notify = server_cursor_motion_absolute;
	wl_signal_add(&server.cursor->events.motion_absolute,
			&server.cursor_motion_absolute);
	server.cursor_button.notify = server_cursor_button;
	wl_signal_add(&server.cursor->events.button, &server.cursor_button);
	server.cursor_axis.notify = server_cursor_axis;
	wl_signal_add(&server.cursor->events.axis, &server.cursor_axis);
	server.cursor_frame.notify = server_cursor_frame;
	wl_signal_add(&server.cursor->events.frame, &server.cursor_frame);
	server.cursor_touch_down.notify = server_cursor_touch_down;
	wl_signal_add(&server.cursor->events.touch_down,
		&server.cursor_touch_down);
	server.cursor_touch_motion.notify = server_cursor_touch_motion;
	wl_signal_add(&server.cursor->events.touch_motion,
		&server.cursor_touch_motion);
	server.cursor_touch_up.notify = server_cursor_touch_up;
	wl_signal_add(&server.cursor->events.touch_up, &server.cursor_touch_up);
	server.cursor_touch_frame.notify = server_cursor_touch_frame;
	wl_signal_add(&server.cursor->events.touch_frame,
		&server.cursor_touch_frame);

	/*
	 * Configures a seat, which is a single "seat" at which a user sits and
	 * operates the computer. This conceptually includes up to one keyboard,
	 * pointer, touch, and drawing tablet device. We also rig up a listener to
	 * let us know when new input devices are available on the backend.
	 */
	wl_list_init(&server.keyboards);
	server.new_input.notify = server_new_input;
	wl_signal_add(&server.backend->events.new_input, &server.new_input);
	server.seat = wlr_seat_create(server.wl_display, "seat0");

	/* Bring up XWayland so X11 clients can map windows.  The seat has to
	 * exist first: wlr_xwayland_set_seat() feeds it keyboard/pointer focus. */
	server.xwayland = wlr_xwayland_create(server.wl_display,
		server.compositor, false);
	if (server.xwayland != NULL) {
		server.new_xwayland_surface.notify = server_new_xwayland_surface;
		wl_signal_add(&server.xwayland->events.new_surface,
			&server.new_xwayland_surface);
		server.xwayland_ready.notify = server_xwayland_ready;
		wl_signal_add(&server.xwayland->events.ready,
			&server.xwayland_ready);
		wlr_xwayland_set_seat(server.xwayland, server.seat);
	}

	/* Idle management: understand ext-idle-notify-v1 (so clients can observe
	 * idleness, e.g. a screen locker) and idle-inhibit-v1 (so a video player
	 * can keep the display awake).  The compositor's own one-second timer is
	 * what actually blanks the panel and requests suspend. */
	server.idle_notifier = wlr_idle_notifier_v1_create(server.wl_display);
	server.idle_inhibit = wlr_idle_inhibit_v1_create(server.wl_display);
	if (server.idle_inhibit != NULL) {
		server.new_idle_inhibitor.notify = idle_inhibitor_new;
		wl_signal_add(&server.idle_inhibit->events.new_inhibitor,
			&server.new_idle_inhibitor);
	}

	/*
	 * Test hook: expose the wlroots virtual-pointer protocol so an automated
	 * harness (wlrctl) can drive the cursor for UI verification on a headless
	 * build host.  Off unless explicitly requested, because with it enabled
	 * any connected client could move the pointer and click on its own.
	 */
	if (getenv("POLLUX_VIRTUAL_INPUT") != NULL) {
		update_seat_capabilities(&server);
		server.virtual_pointer_mgr =
			wlr_virtual_pointer_manager_v1_create(server.wl_display);
		server.new_virtual_pointer.notify = server_new_virtual_pointer;
		wl_signal_add(&server.virtual_pointer_mgr->events.new_virtual_pointer,
			&server.new_virtual_pointer);
		server.virtual_keyboard_mgr =
			wlr_virtual_keyboard_manager_v1_create(server.wl_display);
		server.new_virtual_keyboard.notify = server_new_virtual_keyboard;
		wl_signal_add(&server.virtual_keyboard_mgr->events.new_virtual_keyboard,
			&server.new_virtual_keyboard);
		wlr_log(WLR_INFO, "virtual pointer and keyboard managers enabled "
			"(test hook)");
	}
	server.request_cursor.notify = seat_request_cursor;
	wl_signal_add(&server.seat->events.request_set_cursor,
			&server.request_cursor);
	server.pointer_focus_change.notify = seat_pointer_focus_change;
	wl_signal_add(&server.seat->pointer_state.events.focus_change,
			&server.pointer_focus_change);
	server.request_set_selection.notify = seat_request_set_selection;
	wl_signal_add(&server.seat->events.request_set_selection,
			&server.request_set_selection);
	server.request_set_primary_selection.notify =
		seat_request_set_primary_selection;
	wl_signal_add(&server.seat->events.request_set_primary_selection,
			&server.request_set_primary_selection);

	/* Add a Unix socket to the Wayland display. */
	const char *socket = wl_display_add_socket_auto(server.wl_display);
	if (!socket) {
		wlr_backend_destroy(server.backend);
		return 1;
	}

	/* Start the backend. This will enumerate outputs and inputs, become the DRM
	 * master, etc */
	if (!wlr_backend_start(server.backend)) {
		wlr_backend_destroy(server.backend);
		wl_display_destroy(server.wl_display);
		return 1;
	}

	/* Test hook: resize the outputs before any client connects. */
	apply_test_output_size(&server);

	/* A DRM node with no connected display (this laptop's NVIDIA GPU, for
	 * example) starts fine but has no output: the login client then draws into
	 * nothing and the greeter waits on a black screen. Exit with an error so
	 * the greeter moves on to the next card instead of hanging here. */
	bool has_enabled_output = false;
	struct polluxdesk_output *startup_output;
	wl_list_for_each(startup_output, &server.outputs, link) {
		if (startup_output->wlr_output->enabled) {
			has_enabled_output = true;
			break;
		}
	}
	if (!has_enabled_output && wlr_backend_is_drm(server.backend)) {
		wlr_log(WLR_ERROR, "no enabled output on this backend, exiting");
		/* Exit without unwinding: libwayland already has clients by now
		 * (Xwayland is connected), and wl_display_destroy() without destroying
		 * them aborts with SIGABRT -- that crash is what the kernel logged on
		 * the build host, and the abnormal exit is one of the reasons the
		 * screen came back only after switching VTs. The kernel closes the DRM
		 * fd and the seatd session on exit; that is all the next card's
		 * compositor needs. */
		_exit(1);
	}

	/* Start the idle clock once the backend is running: outputs and inputs
	 * exist, and the first tick should not race device enumeration. */
	server.last_activity = power_now_seconds();
	server.power_timer = wl_event_loop_add_timer(
		wl_display_get_event_loop(server.wl_display),
		power_timer_cb, &server);
	if (server.power_timer != NULL) {
		wl_event_source_timer_update(server.power_timer, 1000);
	}

	/* Login/splash transitions: armed only while a login screen or splash is
	 * waiting for its wall-clock fallback, so a client that stops committing
	 * cannot strand the screen on the bare wallpaper. */
	server.login_transition_timer = wl_event_loop_add_timer(
		wl_display_get_event_loop(server.wl_display),
		login_transition_timer_cb, &server);

	server.transition_timer = wl_event_loop_add_timer(
		wl_display_get_event_loop(server.wl_display),
		transition_timer_cb, &server);

	/* Set the WAYLAND_DISPLAY environment variable to our socket and run the
	 * startup command if requested. */
	setenv("WAYLAND_DISPLAY", socket, true);
	if (startup_cmd) {
		if (fork() == 0) {
			execl("/bin/sh", "/bin/sh", "-c", startup_cmd, (void *)NULL);
		}
	}
	/* Run the Wayland event loop. This does not return until you exit the
	 * compositor. Starting the backend rigged up all of the necessary event
	 * loop configuration to listen to libinput events, DRM events, generate
	 * frame events at the refresh rate, and so on. */
	wlr_log(WLR_INFO, "Running Wayland compositor on WAYLAND_DISPLAY=%s",
			socket);

	/* Publish the pid so clients can signal us without having to match our
	 * name, which BSD truncates to 19 characters. */
	{
		const char *home = getenv("HOME");
		if (home != NULL) {
			char dir[1024];
			char path[1088];
			snprintf(dir, sizeof(dir), "%s/.config/polluxdesk", home);
			mkdir(dir, 0755);
			snprintf(path, sizeof(path), "%s/compositor.pid", dir);
			FILE *pidFile = fopen(path, "w");
			if (pidFile != NULL) {
				fprintf(pidFile, "%ld\n", (long)getpid());
				fclose(pidFile);
			}
		}
	}

	/* Publish an empty window list before anything can connect. The desktop
	 * shell trusts the file only while the process named in it is alive, so
	 * a compositor that starts and finds no windows has to say so -- else a
	 * shell starting later would read the previous compositor's list and
	 * draw running indicators for windows that no longer exist. */
	write_window_state(&server);

	wl_display_run(server.wl_display);


	/* Once wl_display_run returns, we destroy all clients then shut down the
	 * server. */
	if (server.power_timer != NULL) {
		wl_event_source_remove(server.power_timer);
		server.power_timer = NULL;
	}
	if (server.idle_inhibit != NULL) {
		wl_list_remove(&server.new_idle_inhibitor.link);
	}
	if (server.xwayland != NULL) {
		wl_list_remove(&server.new_xwayland_surface.link);
		wl_list_remove(&server.xwayland_ready.link);
		wlr_xwayland_destroy(server.xwayland);
		server.xwayland = NULL;
	}

	wl_display_destroy_clients(server.wl_display);

	wl_list_remove(&server.new_xdg_toplevel.link);
	wl_list_remove(&server.new_xdg_popup.link);
	wl_list_remove(&server.new_xdg_decoration.link);

	wl_list_remove(&server.cursor_motion.link);
	wl_list_remove(&server.cursor_motion_absolute.link);
	wl_list_remove(&server.cursor_button.link);
	wl_list_remove(&server.cursor_axis.link);
	wl_list_remove(&server.cursor_frame.link);

	wl_list_remove(&server.new_input.link);
	wl_list_remove(&server.request_cursor.link);
	wl_list_remove(&server.pointer_focus_change.link);
	wl_list_remove(&server.request_set_selection.link);
	wl_list_remove(&server.request_set_primary_selection.link);

	wl_list_remove(&server.new_output.link);

	wlr_scene_node_destroy(&server.scene->tree.node);

	if (server.resize_cursor_h != NULL) {
		wlr_buffer_drop(server.resize_cursor_h);
	}
	if (server.resize_cursor_v != NULL) {
		wlr_buffer_drop(server.resize_cursor_v);
	}
	if (server.resize_cursor_nwse != NULL) {
		wlr_buffer_drop(server.resize_cursor_nwse);
	}
	if (server.resize_cursor_nesw != NULL) {
		wlr_buffer_drop(server.resize_cursor_nesw);
	}

	wlr_xcursor_manager_destroy(server.cursor_mgr);
	wlr_cursor_destroy(server.cursor);
	wlr_allocator_destroy(server.allocator);
	wlr_renderer_destroy(server.renderer);
	wlr_backend_destroy(server.backend);
	wl_display_destroy(server.wl_display);
	return 0;
}

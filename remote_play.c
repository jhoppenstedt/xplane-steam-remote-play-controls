#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <xinput.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "XPLMDataAccess.h"
#include "XPLMDisplay.h"
#include "XPLMGraphics.h"
#include "XPLMMenus.h"
#include "XPLMPlugin.h"
#include "XPLMProcessing.h"
#include "XPLMUtilities.h"
#include "command_catalog.h"

static const char *const prefix = "[Steam Remote Play Flight Controls] ";
static XPLMDataRef pitch, roll, yaw, pitch_override, roll_override, yaw_override, global_override;
static XPLMDataRef pfc_yoke;
static XPLMDataRef pilot_yaw, pilot_yaw_override, on_ground;
static int owns_pilot_yaw;
static XPLMMenuID plugins, menu;
static XPLMFlightLoopID loop;
static int menu_item = -1;
static int active_slot = -1;
static int automatic_both;
enum {
    LOG_SLOTS = -2, DISABLE = -1, STEAM_DECK = 0, CONNECTED_CONTROLLER = 1,
    MODE_1 = 2, MODE_2 = 3, INPUT_MAPPINGS = 4, BOTH_CONTROLLERS = 5, SEPARATOR = 6
};
static int mode = MODE_1;
static int changed_pfc_yoke;
static struct { int action; const char *label; int index; } menu_items[] = {
    {INPUT_MAPPINGS, "Input mappings...", -1},
    {SEPARATOR, NULL, -1},
    {MODE_1, "Mode 1 - right stick pitch / roll", -1},
    {MODE_2, "Mode 2 - left stick pitch / roll", -1},
    {DISABLE, "Disable controls", -1},
    {SEPARATOR, NULL, -1},
    {BOTH_CONTROLLERS, "Both controllers", -1},
    {STEAM_DECK, "Steam Deck", -1},
    {CONNECTED_CONTROLLER, "Controller", -1},
    {SEPARATOR, NULL, -1},
    {LOG_SLOTS, "Log controller slots to Log.txt", -1}
};
static const char *const controller_names[] = {"Steam Deck", "Controller"};

static void check_menu_action(int action, XPLMMenuCheck check)
{
    for (size_t i = 0; i < sizeof menu_items / sizeof menu_items[0]; ++i)
        if (menu_items[i].action == action && menu_items[i].index >= 0) {
            XPLMCheckMenuItem(menu, menu_items[i].index, check);
            return;
        }
}

static const struct { const char *label, *key; unsigned bit; } inputs[] = {
    {"A", "A", XINPUT_GAMEPAD_A}, {"B", "B", XINPUT_GAMEPAD_B},
    {"X", "X", XINPUT_GAMEPAD_X}, {"Y", "Y", XINPUT_GAMEPAD_Y},
    {"Left bumper", "LB", XINPUT_GAMEPAD_LEFT_SHOULDER},
    {"Right bumper", "RB", XINPUT_GAMEPAD_RIGHT_SHOULDER},
    {"Left trigger", "LT", 1u << 16}, {"Right trigger", "RT", 1u << 17},
    {"D-pad up", "DUp", XINPUT_GAMEPAD_DPAD_UP},
    {"D-pad down", "DDown", XINPUT_GAMEPAD_DPAD_DOWN},
    {"D-pad left", "DLeft", XINPUT_GAMEPAD_DPAD_LEFT},
    {"D-pad right", "DRight", XINPUT_GAMEPAD_DPAD_RIGHT},
    {"Left stick click", "LStick", XINPUT_GAMEPAD_LEFT_THUMB},
    {"Right stick click", "RStick", XINPUT_GAMEPAD_RIGHT_THUMB},
    {"View / Back", "Back", XINPUT_GAMEPAD_BACK},
    {"Menu / Start", "Start", XINPUT_GAMEPAD_START},
    {"Grip L4", "GripL4", 1u << 18}, {"Grip R4", "GripR4", 1u << 19},
    {"Grip L5", "GripL5", 1u << 20}, {"Grip R5", "GripR5", 1u << 21}
};

static const struct { const char *path, *description; } grip_commands[] = {
    {"remote_play_controls/grip_l4", "Remote Play Grip L4"},
    {"remote_play_controls/grip_r4", "Remote Play Grip R4"},
    {"remote_play_controls/grip_l5", "Remote Play Grip L5"},
    {"remote_play_controls/grip_r5", "Remote Play Grip R5"}
};

static struct { const char *label, *path; XPLMCommandRef ref; } flight_commands[] = {
    {"Unassigned", NULL, NULL},
    {"Brakes (hold)", "sim/flight_controls/brakes_regular", NULL},
    {"Parking brake", "sim/flight_controls/brakes_toggle_max", NULL},
    {"Landing gear toggle", "sim/flight_controls/landing_gear_toggle", NULL},
    {"Flaps up one notch", "sim/flight_controls/flaps_up", NULL},
    {"Flaps down one notch", "sim/flight_controls/flaps_down", NULL},
    {"Speedbrake retract", "sim/flight_controls/speed_brakes_up_one", NULL},
    {"Speedbrake extend", "sim/flight_controls/speed_brakes_down_one", NULL},
    {"Throttle increase", "sim/engines/throttle_up", NULL},
    {"Throttle decrease", "sim/engines/throttle_down", NULL},
    {"Pitch trim nose up", "sim/flight_controls/pitch_trim_up", NULL},
    {"Pitch trim nose down", "sim/flight_controls/pitch_trim_down", NULL},
    {"Autopilot disconnect", "sim/autopilot/servos_off_any", NULL},
    {"Forward cockpit view", "sim/view/forward_with_panel", NULL},
    {"Look left", "sim/general/rot_left", NULL},
    {"Look right", "sim/general/rot_right", NULL},
    {"Chase camera (Shift+8)", "sim/view/chase", NULL},
    {"Reverse thrust toggle", "sim/engines/thrust_reverse_toggle", NULL},
    {"Max reverse thrust (hold)", "sim/engines/thrust_reverse_hold", NULL},
    {"Map (M)", "sim/map/show_current", NULL},
    {"Contact ATC (Enter)", "sim/operation/contact_atc", NULL},
    {"Zoom in", "sim/general/zoom_in", NULL},
    {"Zoom out", "sim/general/zoom_out", NULL},
    {"Acknowledge master caution", "sim/annunciator/clear_master_caution", NULL},
    {"Acknowledge master warning", "sim/annunciator/clear_master_warning", NULL},
    {"Pan left (move camera)", "sim/general/left", NULL},
    {"Pan right (move camera)", "sim/general/right", NULL},
    {"Look up (rotate camera)", "sim/general/rot_up", NULL},
    {"Look down (rotate camera)", "sim/general/rot_down", NULL}
};

enum {
    INPUT_COUNT = sizeof inputs / sizeof inputs[0],
    GRIP_COUNT = sizeof grip_commands / sizeof grip_commands[0],
    GAMEPAD_COUNT = INPUT_COUNT - GRIP_COUNT,
    COMMAND_COUNT = sizeof flight_commands / sizeof flight_commands[0],
    WINDOW_WIDTH = 620, WINDOW_HEIGHT = 378, FIRST_ROW = 69, ROW_HEIGHT = 18,
    MAPPING_COLUMN = 132, ACTION_COLUMN = 322, DROPDOWN_WIDTH = 286,
    DROPDOWN_ROWS = 10, DROPDOWN_HEIGHT = 218, DROPDOWN_FIRST_ROW = 30,
    CONTROLLER_COUNT = sizeof controller_names / sizeof controller_names[0]
};
static int bindings[INPUT_COUNT];
static int selected_input;
static int action_offset;
static int dropdown_open;
static int show_all_actions;
static char action_search[64];
static CommandCatalog catalog, pending_catalog;
static HANDLE catalog_thread;
static int catalog_loaded;
static char command_file[1024];
static unsigned short catalog_port = 8086;
static char **extra_paths;
static XPLMCommandRef *extra_refs;
static int extra_count;
static XPLMCommandRef running_commands[INPUT_COUNT];
static int show_grips;
static unsigned blocked_inputs[CONTROLLER_COUNT];
static int controller_ready[CONTROLLER_COUNT];
static XPLMCommandRef grip_refs[GRIP_COUNT];
static unsigned grip_masks[GRIP_COUNT];
static unsigned held_grips, blocked_grips, gamepad_buttons;
static XPLMWindowID mapping_window;
static char bindings_path[1024];
static const char *mapping_status = "";

typedef struct { float pitch, roll, yaw; } FlightAxes;

static void log_message(const char *message)
{
    XPLMDebugString(prefix);
    XPLMDebugString(message);
    XPLMDebugString("\n");
}

static const char *command_path(int action)
{
    return action < COMMAND_COUNT ? flight_commands[action].path : extra_paths[action - COMMAND_COUNT];
}

static const char *action_label(int action)
{
    if (action < COMMAND_COUNT)
        return flight_commands[action].label;
    const char *path = command_path(action);
    const char *leaf = strrchr(path, '/');
    return leaf ? leaf + 1 : path;
}

static XPLMCommandRef command_ref(int action)
{
    return action < COMMAND_COUNT ? flight_commands[action].ref : extra_refs[action - COMMAND_COUNT];
}

static int remember_command(const char *path)
{
    if (!path || !*path || strncmp(path, "remote_play_controls/", 21) == 0)
        return 0;
    for (int i = 1; i < COMMAND_COUNT + extra_count; ++i)
        if (strcmp(path, command_path(i)) == 0)
            return i;

    char *copy = _strdup(path);
    if (!copy)
        return 0;
    char **paths = realloc(extra_paths, (size_t)(extra_count + 1) * sizeof *paths);
    if (!paths) {
        free(copy);
        return 0;
    }
    extra_paths = paths;
    XPLMCommandRef *refs = realloc(extra_refs, (size_t)(extra_count + 1) * sizeof *refs);
    if (!refs) {
        free(copy);
        return 0;
    }
    extra_refs = refs;
    extra_paths[extra_count] = copy;
    extra_refs[extra_count] = XPLMFindCommand(copy);
    return COMMAND_COUNT + extra_count++;
}

static DWORD WINAPI read_catalog(void *unused)
{
    (void)unused;
    load_catalog(&pending_catalog, command_file, catalog_port);
    return 0;
}

static int *catalog_matches;
static int match_count;

static int search_character(int ch)
{
    return ch == '_' || ch == '-' || ch == '/' ? ' ' : tolower((unsigned char)ch);
}

static int matches_search(const char *path)
{
    for (const char *start = path; *start; ++start) {
        const char *a = start;
        const char *b = action_search;
        while (*a && *b && search_character(*a) == search_character(*b)) {
            ++a;
            ++b;
        }
        if (!*b)
            return 1;
    }
    return !action_search[0];
}

static void filter_catalog(void)
{
    match_count = 0;
    for (int i = 0; catalog_matches && i < catalog.count; ++i) {
        const char *path = catalog.names[i];
        if (strncmp(path, "remote_play_controls/", 21) == 0 ||
            (i > 0 && strcmp(path, catalog.names[i - 1]) == 0))
            continue;
        if (matches_search(path))
            catalog_matches[match_count++] = i;
    }
    action_offset = 0;
}

static void refresh_catalog(void)
{
    if (catalog_thread)
        return;
    catalog_thread = CreateThread(NULL, 0, read_catalog, NULL, 0, NULL);
    if (!catalog_thread)
        mapping_status = "Could not start the command list loader.";
}

static void collect_catalog(void)
{
    if (catalog_thread && WaitForSingleObject(catalog_thread, 0) == WAIT_OBJECT_0) {
        CloseHandle(catalog_thread);
        catalog_thread = NULL;
        free_catalog(&catalog);
        catalog = pending_catalog;
        pending_catalog = (CommandCatalog){0};
        catalog_loaded = 1;
        free(catalog_matches);
        catalog_matches = catalog.count ? malloc((size_t)catalog.count * sizeof *catalog_matches) : NULL;
        filter_catalog();
    }
}

static unsigned button_mask(XINPUT_GAMEPAD pad)
{
    unsigned mask = pad.wButtons;
    if (pad.bLeftTrigger >= 128)
        mask |= 1u << 16;
    if (pad.bRightTrigger >= 128)
        mask |= 1u << 17;
    return mask;
}

static void load_bindings(void)
{
    XPLMGetPrefsPath(bindings_path);
    char *filename = strrchr(bindings_path, '\\');
    char *forward_slash = strrchr(bindings_path, '/');
    if (forward_slash && (!filename || forward_slash > filename))
        filename = forward_slash;
    const char name[] = "Steam Remote Play Flight Controls.ini";
    if (filename && (size_t)(filename + 1 - bindings_path) + sizeof name <= sizeof bindings_path)
        memcpy(filename + 1, name, sizeof name);
    else
        bindings_path[0] = '\0';

    for (int i = 1; i < COMMAND_COUNT; ++i)
        flight_commands[i].ref = XPLMFindCommand(flight_commands[i].path);
    for (int i = 0; bindings_path[0] && i < INPUT_COUNT; ++i) {
        char path[1024];
        GetPrivateProfileStringA("Bindings", inputs[i].key, "", path, sizeof path, bindings_path);
        bindings[i] = remember_command(path);
    }
}

static int includes_command(const XPLMCommandRef list[INPUT_COUNT], XPLMCommandRef ref)
{
    for (int i = 0; i < INPUT_COUNT; ++i)
        if (list[i] == ref)
            return 1;
    return 0;
}

static void dispatch_buttons(unsigned mask)
{
    XPLMCommandRef desired[INPUT_COUNT] = {0};
    int count = 0;
    for (int i = 0; i < INPUT_COUNT; ++i) {
        if (mask & inputs[i].bit) {
            const XPLMCommandRef ref = command_ref(bindings[i]);
            if (ref && !includes_command(desired, ref))
                desired[count++] = ref;
        }
    }
    for (int i = 0; i < INPUT_COUNT; ++i)
        if (running_commands[i] && !includes_command(desired, running_commands[i]))
            XPLMCommandEnd(running_commands[i]);
    for (int i = 0; i < count; ++i)
        if (!includes_command(running_commands, desired[i]))
            XPLMCommandBegin(desired[i]);
    memcpy(running_commands, desired, sizeof running_commands);
}

static int grip_command(XPLMCommandRef command, XPLMCommandPhase phase, void *refcon)
{
    (void)command;
    const unsigned bit = *(const unsigned *)refcon;
    if (phase == xplm_CommandBegin) {
        held_grips |= bit;
        if (active_slot < 0 || (mapping_window && XPLMGetWindowIsVisible(mapping_window)))
            blocked_grips |= bit;
    } else if (phase == xplm_CommandEnd) {
        held_grips &= ~bit;
        blocked_grips &= ~bit;
    } else {
        return 1;
    }
    if (active_slot >= 0 && !(mapping_window && XPLMGetWindowIsVisible(mapping_window)))
        dispatch_buttons(gamepad_buttons | (held_grips & ~blocked_grips));
    return 1;
}

static int uses_controller(int selection, int index)
{
    return selection == BOTH_CONTROLLERS || selection == index;
}

static unsigned read_preview(void)
{
    XINPUT_STATE state = {0};
    unsigned buttons = 0;
    for (int i = 0; i < CONTROLLER_COUNT; ++i)
        if ((active_slot < 0 || uses_controller(active_slot, i)) &&
            XInputGetState((DWORD)i, &state) == ERROR_SUCCESS)
            buttons |= button_mask(state.Gamepad);
    return buttons | held_grips;
}

static void scroll_actions(int delta)
{
    const int count = show_all_actions ? match_count + 1 : COMMAND_COUNT;
    const int limit = count > DROPDOWN_ROWS ? count - DROPDOWN_ROWS : 0;
    action_offset += delta;
    if (action_offset < 0)
        action_offset = 0;
    if (action_offset > limit)
        action_offset = limit;
}

static void close_dropdown(void)
{
    dropdown_open = 0;
    if (mapping_window && XPLMHasKeyboardFocus(mapping_window))
        XPLMTakeKeyboardFocus(NULL);
}

static void search_actions(XPLMWindowID window, char key, XPLMKeyFlags flags,
                           char virtual_key, void *refcon, int losing_focus)
{
    (void)window;
    (void)refcon;
    if (losing_focus || !dropdown_open || !show_all_actions || !(flags & xplm_DownFlag))
        return;
    size_t length = strlen(action_search);
    if (virtual_key == XPLM_VK_ESCAPE) {
        close_dropdown();
        return;
    }
    if (virtual_key == XPLM_VK_BACK && length)
        action_search[length - 1] = '\0';
    else if ((unsigned char)key >= 32 && (unsigned char)key <= 126 &&
             length + 1 < sizeof action_search) {
        action_search[length] = key;
        action_search[length + 1] = '\0';
    }
    filter_catalog();
}

static int dropdown_top(void)
{
    const int row = selected_input - (show_grips ? GAMEPAD_COUNT : 0);
    const int preferred = FIRST_ROW + row * ROW_HEIGHT - 15;
    const int latest = WINDOW_HEIGHT - DROPDOWN_HEIGHT - 34;
    return preferred < latest ? preferred : latest;
}

static int in_dropdown(int x, int y)
{
    return dropdown_open && x >= ACTION_COLUMN && x < ACTION_COLUMN + DROPDOWN_WIDTH &&
           y >= dropdown_top() && y < dropdown_top() + DROPDOWN_HEIGHT;
}

static int scroll_mapping_window(XPLMWindowID window, int x, int y, int wheel,
                                 int clicks, void *refcon)
{
    (void)refcon;
    int left, top;
    XPLMGetWindowGeometry(window, &left, &top, NULL, NULL);
    if (wheel == 0 && clicks != 0 && in_dropdown(x - left, top - y))
        scroll_actions(clicks > 0 ? -1 : 1);
    return 1;
}

static void draw_clipped(float *color, int x, int y, const char *text, int width)
{
    const XPLMFontID font = xplmFont_Proportional;
    const int length = (int)strlen(text);
    if (XPLMMeasureString(font, text, length) <= width) {
        XPLMDrawString(color, x, y, text, NULL, font);
        return;
    }
    int keep = length < 255 ? length : 255;
    const int dots = (int)XPLMMeasureString(font, "...", 3);
    while (keep && XPLMMeasureString(font, text, keep) > width - dots)
        --keep;
    char clipped[260];
    snprintf(clipped, sizeof clipped, "%.*s...", keep, text);
    XPLMDrawString(color, x, y, clipped, NULL, font);
}

static void draw_mapping_window(XPLMWindowID window, void *refcon)
{
    (void)refcon;
    int left, top;
    XPLMGetWindowGeometry(window, &left, &top, NULL, NULL);
    float white[] = {0.94f, 0.96f, 1.0f};
    float muted[] = {0.67f, 0.75f, 0.82f};
    float accent[] = {0.45f, 0.85f, 1.0f};
    float live[] = {0.55f, 1.0f, 0.60f};
    const unsigned preview = read_preview();
    const XPLMFontID font = xplmFont_Proportional;
    collect_catalog();

    XPLMDrawString(white, left + 16, top - 24, "Click a mapping to choose an action.", NULL, font);
    XPLMDrawString(accent, left + ACTION_COLUMN, top - 24,
                   show_all_actions ? "[x] Show all X-Plane actions" : "[ ] Show all X-Plane actions",
                   NULL, font);
    const char *hint = show_grips ? "In X-Plane Keyboard settings, search for Remote Play Grip." :
                                    "Press an input to highlight it. Triggers act as buttons.";
    XPLMDrawString(muted, left + 16, top - 42, hint, NULL, font);
    XPLMDrawString(accent, left + 16, top - 54, show_grips ? "[Grips]" : "[Gamepad]", NULL, font);
    XPLMDrawString(muted, left + MAPPING_COLUMN, top - 54, "Current mapping", NULL, font);
    const int input_start = show_grips ? GAMEPAD_COUNT : 0;
    const int input_end = show_grips ? INPUT_COUNT : GAMEPAD_COUNT;
    for (int i = input_start; i < input_end; ++i) {
        const int y = top - FIRST_ROW - (i - input_start) * ROW_HEIGHT;
        const int open = dropdown_open && i == selected_input;
        float *color = open ? accent : white;
        XPLMDrawString(preview & inputs[i].bit ? live : color, left + 16, y, inputs[i].label, NULL, font);
        XPLMDrawTranslucentDarkBox(left + MAPPING_COLUMN - 5, y + 12,
                                  left + ACTION_COLUMN - 6, y - 4);
        draw_clipped(color, left + MAPPING_COLUMN, y, action_label(bindings[i]),
                     ACTION_COLUMN - MAPPING_COLUMN - 28);
        XPLMDrawString(accent, left + ACTION_COLUMN - 20, y, open ? "^" : "v", NULL, font);
    }
    if (dropdown_open) {
        const int x = left + ACTION_COLUMN;
        const int y = top - dropdown_top();
        const int count = show_all_actions ? match_count + 1 : COMMAND_COUNT;
        if (show_all_actions) {
            char search_label[80];
            snprintf(search_label, sizeof search_label, "Search: %s",
                     action_search[0] ? action_search : "click and type");
            XPLMDrawTranslucentDarkBox(x, top - 30, x + DROPDOWN_WIDTH, top - 48);
            draw_clipped(white, x + 7, top - 43, search_label, DROPDOWN_WIDTH - 14);
        }
        XPLMDrawTranslucentDarkBox(x, y, x + DROPDOWN_WIDTH, y - DROPDOWN_HEIGHT);
        XPLMDrawString(accent, x + 12, y - 14, inputs[selected_input].label, NULL, font);
        for (int row = 0; row < DROPDOWN_ROWS && row + action_offset < count; ++row) {
            const int i = row + action_offset;
            const int baseline = y - DROPDOWN_FIRST_ROW - row * ROW_HEIGHT;
            const char *bound_path = command_path(bindings[selected_input]);
            const char *path = show_all_actions && i ? catalog.names[catalog_matches[i - 1]] : NULL;
            const int assigned = show_all_actions ?
                (path ? bound_path && strcmp(path, bound_path) == 0 : !bound_path) :
                i == bindings[selected_input];
            float *color = !show_all_actions && i && !command_ref(i) ? muted : white;
            if (assigned) {
                XPLMDrawTranslucentDarkBox(x + 3, baseline + 12, x + DROPDOWN_WIDTH - 3, baseline - 4);
                XPLMDrawString(accent, x + 8, baseline, ">", NULL, font);
                color = accent;
            }
            draw_clipped(color, x + 20, baseline, path ? path : action_label(i), DROPDOWN_WIDTH - 27);
        }
        const int last = action_offset + DROPDOWN_ROWS < count ? action_offset + DROPDOWN_ROWS : count;
        char range[64];
        if (show_all_actions && count == 1)
            snprintf(range, sizeof range, "%s", catalog_thread ? "Loading actions..." :
                     (!catalog_loaded || !catalog.count ? "Command list unavailable" : "No matches"));
        else
            snprintf(range, sizeof range, "%d-%d of %d%s", action_offset + 1, last, count,
                     show_all_actions && !catalog.live ? " (built-in)" : "");
        const int footer = y - DROPDOWN_HEIGHT + 9;
        XPLMDrawString(action_offset > 0 ? accent : muted, x + 12, footer, "[Up]", NULL, font);
        XPLMDrawString(muted, x + 59, footer, range, NULL, font);
        XPLMDrawString(last < count ? accent : muted, x + DROPDOWN_WIDTH - 55, footer, "[Down]", NULL, font);
    }
    XPLMDrawString(muted, left + 16, top - WINDOW_HEIGHT + 14, mapping_status, NULL, font);
    XPLMDrawString(accent, left + WINDOW_WIDTH - 52, top - WINDOW_HEIGHT + 14, "Done", NULL, font);
}

static void save_selected_binding(int action)
{
    if (action >= COMMAND_COUNT && !command_ref(action))
        extra_refs[action - COMMAND_COUNT] = XPLMFindCommand(command_path(action));
    if (action && !command_ref(action)) {
        mapping_status = "This action is unavailable in X-Plane.";
        return;
    }
    bindings[selected_input] = action;
    close_dropdown();
    const char *path = command_path(action);
    if (bindings_path[0] && WritePrivateProfileStringA("Bindings", inputs[selected_input].key,
                                                     path, bindings_path))
        mapping_status = "Mapping saved.";
    else
        mapping_status = "Mapping applied for this session. Could not save.";
}

static int click_mapping_window(XPLMWindowID window, int x, int y,
                                XPLMMouseStatus status, void *refcon)
{
    (void)refcon;
    if (status != xplm_MouseDown)
        return 1;
    int left, top;
    XPLMGetWindowGeometry(window, &left, &top, NULL, NULL);
    x -= left;
    y = top - y;
    if (x >= WINDOW_WIDTH - 64 && y >= WINDOW_HEIGHT - 28) {
        close_dropdown();
        XPLMSetWindowIsVisible(window, 0);
        return 1;
    }
    if (x >= ACTION_COLUMN && y >= 10 && y < 29) {
        show_all_actions = !show_all_actions;
        action_search[0] = '\0';
        filter_catalog();
        if (show_all_actions)
            refresh_catalog();
        else if (XPLMHasKeyboardFocus(window))
            XPLMTakeKeyboardFocus(NULL);
        return 1;
    }
    if (dropdown_open && show_all_actions && x >= ACTION_COLUMN && y >= 30 && y < 49) {
        XPLMTakeKeyboardFocus(window);
        return 1;
    }
    if (in_dropdown(x, y)) {
        const int popup_x = x - ACTION_COLUMN;
        const int popup_y = y - dropdown_top();
        const int first_hit = DROPDOWN_FIRST_ROW - 13;
        if (popup_y >= first_hit && popup_y < first_hit + DROPDOWN_ROWS * ROW_HEIGHT) {
            const int row = action_offset + (popup_y - first_hit) / ROW_HEIGHT;
            if (!show_all_actions) {
                if (row < COMMAND_COUNT)
                    save_selected_binding(row);
            } else if (row == 0) {
                save_selected_binding(0);
            } else if (row <= match_count) {
                const char *path = catalog.names[catalog_matches[row - 1]];
                const int action = remember_command(path);
                if (action)
                    save_selected_binding(action);
                else
                    mapping_status = "Could not assign this action.";
            }
        } else if (popup_y >= DROPDOWN_HEIGHT - 17) {
            if (popup_x < 49)
                scroll_actions(-DROPDOWN_ROWS);
            else if (popup_x >= DROPDOWN_WIDTH - 65)
                scroll_actions(DROPDOWN_ROWS);
        }
        return 1;
    }

    if (x < 120 && y >= 42 && y < FIRST_ROW - 13) {
        show_grips = !show_grips;
        mapping_status = "";
    } else if (x >= 6 && x < ACTION_COLUMN - 6 && y >= FIRST_ROW - 13) {
        const int row = (y - (FIRST_ROW - 13)) / ROW_HEIGHT;
        if (row < (show_grips ? GRIP_COUNT : GAMEPAD_COUNT)) {
            const int next = row + (show_grips ? GAMEPAD_COUNT : 0);
            const int reopen = !dropdown_open || next != selected_input;
            close_dropdown();
            dropdown_open = reopen;
            selected_input = next;
            action_offset = 0;
            if (!show_all_actions && bindings[selected_input] < COMMAND_COUNT)
                scroll_actions(bindings[selected_input] - DROPDOWN_ROWS / 2);
            mapping_status = "";
            return 1;
        }
    }
    close_dropdown();
    return 1;
}

static void show_mapping_window(void)
{
    close_dropdown();
    if (show_all_actions)
        refresh_catalog();
    dispatch_buttons(0);
    gamepad_buttons = 0;
    blocked_grips |= held_grips;
    for (int i = 0; i < CONTROLLER_COUNT; ++i)
        blocked_inputs[i] = ~0u;
    if (!mapping_window) {
        int left, top, right, bottom;
        XPLMGetScreenBoundsGlobal(&left, &top, &right, &bottom);
        XPLMCreateWindow_t settings = {0};
        settings.structSize = sizeof settings;
        settings.left = left + (right - left - WINDOW_WIDTH) / 2;
        settings.top = top - (top - bottom - WINDOW_HEIGHT) / 2;
        settings.right = settings.left + WINDOW_WIDTH;
        settings.bottom = settings.top - WINDOW_HEIGHT;
        settings.visible = 1;
        settings.drawWindowFunc = draw_mapping_window;
        settings.handleKeyFunc = search_actions;
        settings.handleMouseClickFunc = click_mapping_window;
        settings.handleMouseWheelFunc = scroll_mapping_window;
        settings.decorateAsFloatingWindow = xplm_WindowDecorationRoundRectangle;
        settings.layer = xplm_WindowLayerFloatingWindows;
        mapping_window = XPLMCreateWindowEx(&settings);
        if (!mapping_window) {
            log_message("Could not open the input mappings window.");
            return;
        }
        XPLMSetWindowTitle(mapping_window, "Steam Remote Play - Input Mappings");
        XPLMSetWindowResizingLimits(mapping_window, WINDOW_WIDTH, WINDOW_HEIGHT,
                                   WINDOW_WIDTH, WINDOW_HEIGHT);
    }
    XPLMSetWindowIsVisible(mapping_window, 1);
    XPLMBringWindowToFront(mapping_window);
}

static float axis(SHORT raw)
{
    const float deadzone = 0.12f;
    const float value = raw / (raw < 0 ? 32768.0f : 32767.0f);
    if (value > deadzone)
        return (value - deadzone) / (1.0f - deadzone);
    if (value < -deadzone)
        return (value + deadzone) / (1.0f - deadzone);
    return 0.0f;
}

static FlightAxes map_sticks(XINPUT_GAMEPAD pad)
{
    if (mode == MODE_1)
        return (FlightAxes){-axis(pad.sThumbRY), axis(pad.sThumbRX), axis(pad.sThumbLX)};
    return (FlightAxes){-axis(pad.sThumbLY), axis(pad.sThumbLX), axis(pad.sThumbRX)};
}

static int sticks_centered(FlightAxes axes)
{
    return axes.pitch == 0.0f && axes.roll == 0.0f && axes.yaw == 0.0f;
}

static float stronger_axis(float current, float candidate)
{
    return candidate * candidate > current * current ? candidate : current;
}

static void restore_mouse_yoke(void)
{
    if (changed_pfc_yoke) {
        XPLMSetDatai(pfc_yoke, 0);
        changed_pfc_yoke = 0;
    }
}

static void update_mouse_yoke(void)
{
    /* X-Plane suppresses its mouse yoke when it believes a PFC yoke is present. */
    if (active_slot >= 0 && pfc_yoke && !XPLMGetDatai(pfc_yoke)) {
        XPLMSetDatai(pfc_yoke, 1);
        changed_pfc_yoke = 1;
    }
}

static void release_pilot_yaw(void)
{
    if (owns_pilot_yaw) {
        XPLMSetDataf(pilot_yaw, 0.0f);
        XPLMSetDatai(pilot_yaw_override, 0);
        owns_pilot_yaw = 0;
    }
}

static void update_yaw(float input)
{
    /* Pilot rudder input lets the aircraft's own steering logic handle taxiing. */
    if (on_ground && XPLMGetDatai(on_ground) && !XPLMGetDatai(global_override) &&
        (owns_pilot_yaw || !XPLMGetDatai(pilot_yaw_override))) {
        if (!owns_pilot_yaw) {
            XPLMSetDatai(pilot_yaw_override, 1);
            owns_pilot_yaw = 1;
        }
        XPLMSetDataf(yaw, 0.0f);
        XPLMSetDataf(pilot_yaw, input);
    } else {
        release_pilot_yaw();
        XPLMSetDataf(yaw, input);
    }
}

static void release_controls(void)
{
    if (active_slot < 0)
        return;

    dispatch_buttons(0);
    gamepad_buttons = 0;
    blocked_grips |= held_grips;
    XPLMSetDataf(pitch, 0.0f);
    XPLMSetDataf(roll, 0.0f);
    XPLMSetDataf(yaw, 0.0f);
    release_pilot_yaw();
    XPLMSetDatai(pitch_override, 0);
    XPLMSetDatai(roll_override, 0);
    XPLMSetDatai(yaw_override, 0);
    restore_mouse_yoke();
    check_menu_action(active_slot, xplm_Menu_Unchecked);
    active_slot = -1;
}

static int enable_controls(int slot, int report)
{
    int ready[CONTROLLER_COUNT] = {0};
    unsigned blocked[CONTROLLER_COUNT] = {0};
    int connected_count = 0;
    for (int i = 0; i < CONTROLLER_COUNT; ++i) {
        XINPUT_STATE state = {0};
        if (!uses_controller(slot, i) || XInputGetState((DWORD)i, &state) != ERROR_SUCCESS)
            continue;
        if (!sticks_centered(map_sticks(state.Gamepad))) {
            if (report) log_message("Center the sticks on the selected controllers before enabling flight controls.");
            return 0;
        }
        ++connected_count;
        ready[i] = 1;
        blocked[i] = button_mask(state.Gamepad);
    }
    if (!connected_count) {
        if (report) log_message("No selected controllers are connected. Use the diagnostic menu item.");
        return 0;
    }

    release_controls();
    if (XPLMGetDatai(global_override) || XPLMGetDatai(pitch_override) ||
        XPLMGetDatai(roll_override) || XPLMGetDatai(yaw_override)) {
        if (report) log_message("A joystick override is already active. Controls were not enabled.");
        return 0;
    }

    active_slot = slot;
    for (int i = 1; i < COMMAND_COUNT; ++i)
        if (!flight_commands[i].ref)
            flight_commands[i].ref = XPLMFindCommand(flight_commands[i].path);
    for (int i = 0; i < extra_count; ++i)
        extra_refs[i] = XPLMFindCommand(extra_paths[i]);
    memcpy(controller_ready, ready, sizeof controller_ready);
    memcpy(blocked_inputs, blocked, sizeof blocked_inputs);
    XPLMSetDatai(pitch_override, 1);
    XPLMSetDatai(roll_override, 1);
    XPLMSetDatai(yaw_override, 1);
    check_menu_action(slot, xplm_Menu_Checked);
    update_mouse_yoke();
    log_message("Pitch, roll and yaw enabled.");
    return 1;
}

static float update_controls(float elapsed_call, float elapsed_loop,
                             int counter, void *refcon)
{
    (void)elapsed_call;
    (void)elapsed_loop;
    (void)counter;
    (void)refcon;
    if (active_slot < 0) {
        if (!automatic_both)
            return 0.0f;
        if (!enable_controls(BOTH_CONTROLLERS, 0))
            return 0.25f;
    }

    const int editing = mapping_window && XPLMGetWindowIsVisible(mapping_window);
    int connected_count = 0;
    FlightAxes combined = {0};
    unsigned buttons = 0;
    for (int i = 0; i < CONTROLLER_COUNT; ++i) {
        if (!uses_controller(active_slot, i))
            continue;
        XINPUT_STATE state = {0};
        if (XInputGetState((DWORD)i, &state) != ERROR_SUCCESS) {
            controller_ready[i] = 0;
            continue;
        }
        ++connected_count;
        const FlightAxes axes = map_sticks(state.Gamepad);
        const unsigned pressed = button_mask(state.Gamepad);
        if (!controller_ready[i]) {
            if (!sticks_centered(axes))
                continue;
            controller_ready[i] = 1;
            blocked_inputs[i] = pressed;
        }
        combined.pitch = stronger_axis(combined.pitch, axes.pitch);
        combined.roll = stronger_axis(combined.roll, axes.roll);
        combined.yaw = stronger_axis(combined.yaw, axes.yaw);
        blocked_inputs[i] = editing ? pressed : blocked_inputs[i] & pressed;
        buttons |= pressed & ~blocked_inputs[i];
    }
    if (!connected_count) {
        release_controls();
        log_message(automatic_both ? "Controllers disconnected. Waiting to reconnect." : "Controller disconnected. Flight controls released. Re-enable manually.");
        return automatic_both ? 0.25f : 0.0f;
    }

    update_mouse_yoke();
    XPLMSetDataf(pitch, combined.pitch);
    XPLMSetDataf(roll, combined.roll);
    update_yaw(combined.yaw);
    gamepad_buttons = buttons;
    if (!editing)
        dispatch_buttons(buttons | (held_grips & ~blocked_grips));
    return -1.0f;
}

static void menu_action(void *menu_ref, void *item_ref)
{
    (void)menu_ref;
    const int slot = *(const int *)item_ref;
    if (slot == INPUT_MAPPINGS) {
        show_mapping_window();
        return;
    }
    if (slot == LOG_SLOTS) {
        for (DWORD i = 0; i < CONTROLLER_COUNT; ++i) {
            XINPUT_STATE state = {0};
            char line[128];
            if (XInputGetState(i, &state) == ERROR_SUCCESS)
                snprintf(line, sizeof line, "%s (index %lu): connected, left X=%d Y=%d, right X=%d Y=%d",
                         controller_names[i], (unsigned long)i, state.Gamepad.sThumbLX,
                         state.Gamepad.sThumbLY, state.Gamepad.sThumbRX,
                         state.Gamepad.sThumbRY);
            else
                snprintf(line, sizeof line, "%s (index %lu): disconnected",
                         controller_names[i], (unsigned long)i);
            log_message(line);
        }
        return;
    }

    if (slot == DISABLE) {
        automatic_both = 0;
        release_controls();
        log_message("Flight controls disabled.");
        return;
    }

    if (slot == MODE_1 || slot == MODE_2) {
        if (slot == mode)
            return;
        release_controls();
        check_menu_action(mode, xplm_Menu_Unchecked);
        mode = slot;
        check_menu_action(mode, xplm_Menu_Checked);
        if (automatic_both) {
            XPLMScheduleFlightLoop(loop, -1.0f, 1);
            log_message("Mode changed. Both controllers will activate once centered.");
        } else {
            log_message("Mode changed. Center the sticks and enable a controller.");
        }
        return;
    }

    if (enable_controls(slot, 1)) {
        automatic_both = 0;
        XPLMScheduleFlightLoop(loop, -1.0f, 1);
    }
}
PLUGIN_API int XPluginStart(char *name, char *signature, char *description)
{
    strcpy(name, "Steam Remote Play Flight Controls");
    strcpy(signature, "local.remote-play-controls");
    strcpy(description, "Maps a Windows XInput controller to X-Plane flight controls.");

    pitch = XPLMFindDataRef("sim/cockpit2/controls/yoke_pitch_ratio_copilot");
    roll = XPLMFindDataRef("sim/cockpit2/controls/yoke_roll_ratio_copilot");
    yaw = XPLMFindDataRef("sim/cockpit2/controls/yoke_heading_ratio_copilot");
    pitch_override = XPLMFindDataRef("sim/operation/override/override_joystick_pitch_copilot");
    roll_override = XPLMFindDataRef("sim/operation/override/override_joystick_roll_copilot");
    yaw_override = XPLMFindDataRef("sim/operation/override/override_joystick_heading_copilot");
    global_override = XPLMFindDataRef("sim/operation/override/override_joystick");
    pfc_yoke = XPLMFindDataRef("sim/joystick/eq_pfc_yoke");
    pilot_yaw = XPLMFindDataRef("sim/joystick/yoke_heading_ratio");
    pilot_yaw_override = XPLMFindDataRef("sim/operation/override/override_joystick_heading");
    on_ground = XPLMFindDataRef("sim/flightmodel/failures/onground_any");
    if (!pilot_yaw || !pilot_yaw_override || !XPLMCanWriteDataRef(pilot_yaw) ||
        !XPLMCanWriteDataRef(pilot_yaw_override))
        on_ground = NULL;
    if (pfc_yoke && !XPLMCanWriteDataRef(pfc_yoke))
        pfc_yoke = NULL;
    if (!pitch || !roll || !yaw || !pitch_override || !roll_override ||
        !yaw_override || !global_override ||
        !XPLMCanWriteDataRef(pitch) || !XPLMCanWriteDataRef(roll) || !XPLMCanWriteDataRef(yaw) ||
        !XPLMCanWriteDataRef(pitch_override) || !XPLMCanWriteDataRef(roll_override) ||
        !XPLMCanWriteDataRef(yaw_override)) {
        log_message("Required X-Plane flight-control datarefs are unavailable.");
        return 0;
    }

    XPLMCreateFlightLoop_t settings = {
        sizeof settings, xplm_FlightLoop_Phase_BeforeFlightModel, update_controls, NULL
    };
    loop = XPLMCreateFlightLoop(&settings);
    if (!loop)
        return 0;
    load_bindings();
    XPLMGetSystemPath(command_file);
    const size_t root_length = strlen(command_file);
    const char *suffix = "Resources/plugins/Commands.txt";
    const int needs_slash = root_length && command_file[root_length - 1] != '/' &&
                            command_file[root_length - 1] != '\\';
    if (root_length && root_length + needs_slash + strlen(suffix) < sizeof command_file)
        snprintf(command_file + root_length, sizeof command_file - root_length,
                 "%s%s", needs_slash ? "/" : "", suffix);
    else
        command_file[0] = '\0';
    if (bindings_path[0]) {
        const UINT port = GetPrivateProfileIntA("Catalog", "Port", 8086, bindings_path);
        if (port > 0 && port <= 65535)
            catalog_port = (unsigned short)port;
    }
    for (int i = 0; i < GRIP_COUNT; ++i) {
        grip_masks[i] = inputs[GAMEPAD_COUNT + i].bit;
        grip_refs[i] = XPLMCreateCommand(grip_commands[i].path, grip_commands[i].description);
        if (grip_refs[i])
            XPLMRegisterCommandHandler(grip_refs[i], grip_command, 1, &grip_masks[i]);
    }

    plugins = XPLMFindPluginsMenu();
    menu_item = XPLMAppendMenuItem(plugins, name, NULL, 0);
    menu = XPLMCreateMenu(name, plugins, menu_item, menu_action, NULL);
    for (size_t i = 0; i < sizeof menu_items / sizeof menu_items[0]; ++i) {
        if (menu_items[i].action == SEPARATOR)
            XPLMAppendMenuSeparator(menu);
        else
            menu_items[i].index = XPLMAppendMenuItem(menu, menu_items[i].label,
                                                    &menu_items[i].action, 0);
    }
    check_menu_action(mode, xplm_Menu_Checked);
    log_message("Loaded. Both controllers will activate when connected and centered.");
    return 1;
}

PLUGIN_API int XPluginEnable(void)
{
    automatic_both = 1;
    XPLMScheduleFlightLoop(loop, -1.0f, 1);
    return 1;
}

PLUGIN_API void XPluginDisable(void)
{
    automatic_both = 0;
    release_controls();
    held_grips = blocked_grips = 0;
    close_dropdown();
    if (mapping_window)
        XPLMSetWindowIsVisible(mapping_window, 0);
    XPLMScheduleFlightLoop(loop, 0.0f, 1);
}

PLUGIN_API void XPluginStop(void)
{
    release_controls();
    close_dropdown();
    if (catalog_thread) {
        WaitForSingleObject(catalog_thread, INFINITE);
        CloseHandle(catalog_thread);
    }
    free_catalog(&catalog);
    free_catalog(&pending_catalog);
    free(catalog_matches);
    for (int i = 0; i < extra_count; ++i)
        free(extra_paths[i]);
    free(extra_paths);
    free(extra_refs);
    for (int i = 0; i < GRIP_COUNT; ++i)
        if (grip_refs[i])
            XPLMUnregisterCommandHandler(grip_refs[i], grip_command, 1, &grip_masks[i]);
    if (mapping_window)
        XPLMDestroyWindow(mapping_window);
    XPLMDestroyFlightLoop(loop);
    XPLMDestroyMenu(menu);
    XPLMRemoveMenuItem(plugins, menu_item);
}

PLUGIN_API void XPluginReceiveMessage(XPLMPluginID sender, int message, void *param)
{
    if (message == XPLM_MSG_PLANE_LOADED && param == NULL) {
        release_controls();
        if (automatic_both)
            XPLMScheduleFlightLoop(loop, -1.0f, 1);
    }
    if (message == XPLM_MSG_WILL_WRITE_PREFS && sender == XPLM_PLUGIN_XPLANE)
        restore_mouse_yoke();
}

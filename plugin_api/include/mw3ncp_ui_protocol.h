// The shared plugin menu. Any plugin can show its settings in it, over the plugin message bus, with no link between
// the two DLLs and no load-order requirement:
//
//   the menu publishes   MW3NCP_UI_QUERY   (no payload) when it opens and while it is open
//   each plugin replies  MW3NCP_UI_SECTION (one MW3NCP_UiSection per page, from inside its subscriber callback)
//   the menu publishes   MW3NCP_UI_SET     (MW3NCP_UiSet) when the player changes something
//
// The plugin that owns a setting applies it and saves it to its own INI. See examples/fun_effects and plugin_menu.
#pragma once

#define MW3NCP_UI_QUERY "ncp.ui.query"
#define MW3NCP_UI_SECTION "ncp.ui.section"
#define MW3NCP_UI_SET "ncp.ui.set"
#define MW3NCP_UI_OPEN "ncp.ui.open" // publish an int: 1 opens the menu, 0 closes it

enum { MW3NCP_UI_TOGGLE = 0, MW3NCP_UI_SLIDER = 1, MW3NCP_UI_BUTTON = 2 };

typedef struct MW3NCP_UiItem {
    char key[32];   // unique within the plugin
    char label[48];
    int type;       // MW3NCP_UI_*
    int value;      // toggle 0/1, slider position, unused for a button
    int minimum, maximum, step; // sliders
} MW3NCP_UiItem;

#define MW3NCP_UI_MAX_ITEMS 30

typedef struct MW3NCP_UiSection {
    char plugin[32]; // who to address MW3NCP_UI_SET to
    char title[32];  // page name in the menu
    int count;
    MW3NCP_UiItem items[MW3NCP_UI_MAX_ITEMS];
} MW3NCP_UiSection;

typedef struct MW3NCP_UiSet {
    char plugin[32];
    char key[32];
    int value; // a button sends 1
} MW3NCP_UiSet;

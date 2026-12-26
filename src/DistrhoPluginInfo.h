// The plugin's identity and features, read by the plugin framework.
#pragma once

#define DISTRHO_PLUGIN_BRAND "Music Toolbox"
#define DISTRHO_PLUGIN_NAME "Music Toolbox Arpeggiator"
#define DISTRHO_PLUGIN_URI "urn:music-toolbox-arpeggiator"

// Hosts find the plugin in saved projects by these two codes: do not change them after a release
#define DISTRHO_PLUGIN_BRAND_ID MuTb
#define DISTRHO_PLUGIN_UNIQUE_ID MTAr

// Many hosts only send notes to instruments, and only load plugins that have an audio output, so
// this is an instrument with a silent stereo output
#define DISTRHO_PLUGIN_IS_SYNTH 1
#define DISTRHO_PLUGIN_NUM_INPUTS 0
#define DISTRHO_PLUGIN_NUM_OUTPUTS 2
#define DISTRHO_PLUGIN_VST3_CATEGORIES "Instrument|Tools"
#define DISTRHO_PLUGIN_WANT_MIDI_INPUT 1
#define DISTRHO_PLUGIN_WANT_MIDI_OUTPUT 1
#define DISTRHO_PLUGIN_WANT_TIMEPOS 1
#define DISTRHO_PLUGIN_WANT_LATENCY 1
#define DISTRHO_PLUGIN_IS_RT_SAFE 1

#define DISTRHO_PLUGIN_HAS_UI 1
#define DISTRHO_PLUGIN_WANT_DIRECT_ACCESS 1    // the display reads what the engine is playing
#define DISTRHO_UI_USE_NANOVG 1
#define DISTRHO_UI_USER_RESIZABLE 1
#define DISTRHO_UI_DEFAULT_WIDTH 960
#define DISTRHO_UI_DEFAULT_HEIGHT 636

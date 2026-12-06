/**
 * @file src/platform/macos/macos_backend.cpp
 * @brief macOS CoreGraphics backend definitions.
 */

// standard includes
#include <algorithm>
#include <array>
#include <bitset>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

// platform includes
#include <ApplicationServices/ApplicationServices.h>
#include <Carbon/Carbon.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <IOKit/hidsystem/IOHIDLib.h>
#include <IOKit/hidsystem/IOHIDParameter.h>
#include <IOKit/hidsystem/IOLLEvent.h>
#include <mach/mach.h>

// local includes
#include "core/backend.hpp"
#include "platform/macos/macos_broker_client.hpp"

namespace lvh::detail {
  namespace macos {

    constexpr auto multi_click_delay = std::chrono::milliseconds(500);  ///< Maximum double-click gap.
    constexpr auto pointer_location_cache_lifetime = std::chrono::milliseconds(50);  ///< Reuse of the last posted pointer location.
    constexpr int wheel_delta = 120;  ///< Windows-style high-resolution wheel delta.
    constexpr double default_scrollwheel_scaling = 0.3125;  ///< Default macOS scroll speed slider position.
    constexpr int default_scroll_lines_per_detent = 5;  ///< Logical lines represented by one default wheel detent.

    /**
     * @brief Mapping from portable Windows-style key code to macOS virtual key code.
     */
    struct KeyCodeMap {
      KeyboardKeyCode portable_key_code;  ///< Portable key code received from the consumer.
      int macos_key_code;  ///< macOS virtual key code sent through CoreGraphics.
    };

    /**
     * @brief Build the portable Windows-style key code to macOS virtual key code map.
     *
     * @return Portable key code map.
     */
    constexpr std::array<KeyCodeMap, 167> make_key_code_map() {
      std::array<KeyCodeMap, 167> result {};
      result[0] = {0x08 /* VKEY_BACK */, kVK_Delete};
      result[1] = {0x09 /* VKEY_TAB */, kVK_Tab};
      result[2] = {0x0A /* VKEY_BACKTAB */, 0x21E4};
      result[3] = {0x0C /* VKEY_CLEAR */, kVK_ANSI_KeypadClear};
      result[4] = {0x0D /* VKEY_RETURN */, kVK_Return};
      result[5] = {0x10 /* VKEY_SHIFT */, kVK_Shift};
      result[6] = {0x11 /* VKEY_CONTROL */, kVK_Control};
      result[7] = {0x12 /* VKEY_MENU */, kVK_Option};
      result[8] = {0x13 /* VKEY_PAUSE */, -1};
      result[9] = {0x14 /* VKEY_CAPITAL */, kVK_CapsLock};
      result[10] = {0x15 /* VKEY_KANA */, kVK_JIS_Kana};
      result[11] = {0x15 /* VKEY_HANGUL */, -1};
      result[12] = {0x17 /* VKEY_JUNJA */, -1};
      result[13] = {0x18 /* VKEY_FINAL */, -1};
      result[14] = {0x19 /* VKEY_HANJA */, -1};
      result[15] = {0x19 /* VKEY_KANJI */, -1};
      result[16] = {0x1B /* VKEY_ESCAPE */, kVK_Escape};
      result[17] = {0x1C /* VKEY_CONVERT */, -1};
      result[18] = {0x1D /* VKEY_NONCONVERT */, -1};
      result[19] = {0x1E /* VKEY_ACCEPT */, -1};
      result[20] = {0x1F /* VKEY_MODECHANGE */, -1};
      result[21] = {0x20 /* VKEY_SPACE */, kVK_Space};
      result[22] = {0x21 /* VKEY_PRIOR */, kVK_PageUp};
      result[23] = {0x22 /* VKEY_NEXT */, kVK_PageDown};
      result[24] = {0x23 /* VKEY_END */, kVK_End};
      result[25] = {0x24 /* VKEY_HOME */, kVK_Home};
      result[26] = {0x25 /* VKEY_LEFT */, kVK_LeftArrow};
      result[27] = {0x26 /* VKEY_UP */, kVK_UpArrow};
      result[28] = {0x27 /* VKEY_RIGHT */, kVK_RightArrow};
      result[29] = {0x28 /* VKEY_DOWN */, kVK_DownArrow};
      result[30] = {0x29 /* VKEY_SELECT */, -1};
      result[31] = {0x2A /* VKEY_PRINT */, -1};
      result[32] = {0x2B /* VKEY_EXECUTE */, -1};
      result[33] = {0x2C /* VKEY_SNAPSHOT */, -1};
      result[34] = {0x2D /* VKEY_INSERT */, kVK_Help};
      result[35] = {0x2E /* VKEY_DELETE */, kVK_ForwardDelete};
      result[36] = {0x2F /* VKEY_HELP */, kVK_Help};
      result[37] = {0x30 /* VKEY_0 */, kVK_ANSI_0};
      result[38] = {0x31 /* VKEY_1 */, kVK_ANSI_1};
      result[39] = {0x32 /* VKEY_2 */, kVK_ANSI_2};
      result[40] = {0x33 /* VKEY_3 */, kVK_ANSI_3};
      result[41] = {0x34 /* VKEY_4 */, kVK_ANSI_4};
      result[42] = {0x35 /* VKEY_5 */, kVK_ANSI_5};
      result[43] = {0x36 /* VKEY_6 */, kVK_ANSI_6};
      result[44] = {0x37 /* VKEY_7 */, kVK_ANSI_7};
      result[45] = {0x38 /* VKEY_8 */, kVK_ANSI_8};
      result[46] = {0x39 /* VKEY_9 */, kVK_ANSI_9};
      result[47] = {0x41 /* VKEY_A */, kVK_ANSI_A};
      result[48] = {0x42 /* VKEY_B */, kVK_ANSI_B};
      result[49] = {0x43 /* VKEY_C */, kVK_ANSI_C};
      result[50] = {0x44 /* VKEY_D */, kVK_ANSI_D};
      result[51] = {0x45 /* VKEY_E */, kVK_ANSI_E};
      result[52] = {0x46 /* VKEY_F */, kVK_ANSI_F};
      result[53] = {0x47 /* VKEY_G */, kVK_ANSI_G};
      result[54] = {0x48 /* VKEY_H */, kVK_ANSI_H};
      result[55] = {0x49 /* VKEY_I */, kVK_ANSI_I};
      result[56] = {0x4A /* VKEY_J */, kVK_ANSI_J};
      result[57] = {0x4B /* VKEY_K */, kVK_ANSI_K};
      result[58] = {0x4C /* VKEY_L */, kVK_ANSI_L};
      result[59] = {0x4D /* VKEY_M */, kVK_ANSI_M};
      result[60] = {0x4E /* VKEY_N */, kVK_ANSI_N};
      result[61] = {0x4F /* VKEY_O */, kVK_ANSI_O};
      result[62] = {0x50 /* VKEY_P */, kVK_ANSI_P};
      result[63] = {0x51 /* VKEY_Q */, kVK_ANSI_Q};
      result[64] = {0x52 /* VKEY_R */, kVK_ANSI_R};
      result[65] = {0x53 /* VKEY_S */, kVK_ANSI_S};
      result[66] = {0x54 /* VKEY_T */, kVK_ANSI_T};
      result[67] = {0x55 /* VKEY_U */, kVK_ANSI_U};
      result[68] = {0x56 /* VKEY_V */, kVK_ANSI_V};
      result[69] = {0x57 /* VKEY_W */, kVK_ANSI_W};
      result[70] = {0x58 /* VKEY_X */, kVK_ANSI_X};
      result[71] = {0x59 /* VKEY_Y */, kVK_ANSI_Y};
      result[72] = {0x5A /* VKEY_Z */, kVK_ANSI_Z};
      result[73] = {0x5B /* VKEY_LWIN */, kVK_Command};
      result[74] = {0x5C /* VKEY_RWIN */, kVK_RightCommand};
      result[75] = {0x5D /* VKEY_APPS */, kVK_RightCommand};
      result[76] = {0x5F /* VKEY_SLEEP */, -1};
      result[77] = {0x60 /* VKEY_NUMPAD0 */, kVK_ANSI_Keypad0};
      result[78] = {0x61 /* VKEY_NUMPAD1 */, kVK_ANSI_Keypad1};
      result[79] = {0x62 /* VKEY_NUMPAD2 */, kVK_ANSI_Keypad2};
      result[80] = {0x63 /* VKEY_NUMPAD3 */, kVK_ANSI_Keypad3};
      result[81] = {0x64 /* VKEY_NUMPAD4 */, kVK_ANSI_Keypad4};
      result[82] = {0x65 /* VKEY_NUMPAD5 */, kVK_ANSI_Keypad5};
      result[83] = {0x66 /* VKEY_NUMPAD6 */, kVK_ANSI_Keypad6};
      result[84] = {0x67 /* VKEY_NUMPAD7 */, kVK_ANSI_Keypad7};
      result[85] = {0x68 /* VKEY_NUMPAD8 */, kVK_ANSI_Keypad8};
      result[86] = {0x69 /* VKEY_NUMPAD9 */, kVK_ANSI_Keypad9};
      result[87] = {0x6A /* VKEY_MULTIPLY */, kVK_ANSI_KeypadMultiply};
      result[88] = {0x6B /* VKEY_ADD */, kVK_ANSI_KeypadPlus};
      result[89] = {0x6C /* VKEY_SEPARATOR */, -1};
      result[90] = {0x6D /* VKEY_SUBTRACT */, kVK_ANSI_KeypadMinus};
      result[91] = {0x6E /* VKEY_DECIMAL */, kVK_ANSI_KeypadDecimal};
      result[92] = {0x6F /* VKEY_DIVIDE */, kVK_ANSI_KeypadDivide};
      result[93] = {0x70 /* VKEY_F1 */, kVK_F1};
      result[94] = {0x71 /* VKEY_F2 */, kVK_F2};
      result[95] = {0x72 /* VKEY_F3 */, kVK_F3};
      result[96] = {0x73 /* VKEY_F4 */, kVK_F4};
      result[97] = {0x74 /* VKEY_F5 */, kVK_F5};
      result[98] = {0x75 /* VKEY_F6 */, kVK_F6};
      result[99] = {0x76 /* VKEY_F7 */, kVK_F7};
      result[100] = {0x77 /* VKEY_F8 */, kVK_F8};
      result[101] = {0x78 /* VKEY_F9 */, kVK_F9};
      result[102] = {0x79 /* VKEY_F10 */, kVK_F10};
      result[103] = {0x7A /* VKEY_F11 */, kVK_F11};
      result[104] = {0x7B /* VKEY_F12 */, kVK_F12};
      result[105] = {0x7C /* VKEY_F13 */, kVK_F13};
      result[106] = {0x7D /* VKEY_F14 */, kVK_F14};
      result[107] = {0x7E /* VKEY_F15 */, kVK_F15};
      result[108] = {0x7F /* VKEY_F16 */, kVK_F16};
      result[109] = {0x80 /* VKEY_F17 */, kVK_F17};
      result[110] = {0x81 /* VKEY_F18 */, kVK_F18};
      result[111] = {0x82 /* VKEY_F19 */, kVK_F19};
      result[112] = {0x83 /* VKEY_F20 */, kVK_F20};
      result[113] = {0x84 /* VKEY_F21 */, -1};
      result[114] = {0x85 /* VKEY_F22 */, -1};
      result[115] = {0x86 /* VKEY_F23 */, -1};
      result[116] = {0x87 /* VKEY_F24 */, -1};
      result[117] = {0x90 /* VKEY_NUMLOCK */, -1};
      result[118] = {0x91 /* VKEY_SCROLL */, -1};
      result[119] = {0xA0 /* VKEY_LSHIFT */, kVK_Shift};
      result[120] = {0xA1 /* VKEY_RSHIFT */, kVK_RightShift};
      result[121] = {0xA2 /* VKEY_LCONTROL */, kVK_Control};
      result[122] = {0xA3 /* VKEY_RCONTROL */, kVK_RightControl};
      result[123] = {0xA4 /* VKEY_LMENU */, kVK_Option};
      result[124] = {0xA5 /* VKEY_RMENU */, kVK_RightOption};
      result[125] = {0xA6 /* VKEY_BROWSER_BACK */, -1};
      result[126] = {0xA7 /* VKEY_BROWSER_FORWARD */, -1};
      result[127] = {0xA8 /* VKEY_BROWSER_REFRESH */, -1};
      result[128] = {0xA9 /* VKEY_BROWSER_STOP */, -1};
      result[129] = {0xAA /* VKEY_BROWSER_SEARCH */, -1};
      result[130] = {0xAB /* VKEY_BROWSER_FAVORITES */, -1};
      result[131] = {0xAC /* VKEY_BROWSER_HOME */, -1};
      result[132] = {0xAD /* VKEY_VOLUME_MUTE */, -1};
      result[133] = {0xAE /* VKEY_VOLUME_DOWN */, -1};
      result[134] = {0xAF /* VKEY_VOLUME_UP */, -1};
      result[135] = {0xB0 /* VKEY_MEDIA_NEXT_TRACK */, -1};
      result[136] = {0xB1 /* VKEY_MEDIA_PREV_TRACK */, -1};
      result[137] = {0xB2 /* VKEY_MEDIA_STOP */, -1};
      result[138] = {0xB3 /* VKEY_MEDIA_PLAY_PAUSE */, -1};
      result[139] = {0xB4 /* VKEY_MEDIA_LAUNCH_MAIL */, -1};
      result[140] = {0xB5 /* VKEY_MEDIA_LAUNCH_MEDIA_SELECT */, -1};
      result[141] = {0xB6 /* VKEY_MEDIA_LAUNCH_APP1 */, -1};
      result[142] = {0xB7 /* VKEY_MEDIA_LAUNCH_APP2 */, -1};
      result[143] = {0xBA /* VKEY_OEM_1 */, kVK_ANSI_Semicolon};
      result[144] = {0xBB /* VKEY_OEM_PLUS */, kVK_ANSI_Equal};
      result[145] = {0xBC /* VKEY_OEM_COMMA */, kVK_ANSI_Comma};
      result[146] = {0xBD /* VKEY_OEM_MINUS */, kVK_ANSI_Minus};
      result[147] = {0xBE /* VKEY_OEM_PERIOD */, kVK_ANSI_Period};
      result[148] = {0xBF /* VKEY_OEM_2 */, kVK_ANSI_Slash};
      result[149] = {0xC0 /* VKEY_OEM_3 */, kVK_ANSI_Grave};
      result[150] = {0xDB /* VKEY_OEM_4 */, kVK_ANSI_LeftBracket};
      result[151] = {0xDC /* VKEY_OEM_5 */, kVK_ANSI_Backslash};
      result[152] = {0xDD /* VKEY_OEM_6 */, kVK_ANSI_RightBracket};
      result[153] = {0xDE /* VKEY_OEM_7 */, kVK_ANSI_Quote};
      result[154] = {0xDF /* VKEY_OEM_8 */, -1};
      result[155] = {0xE2 /* VKEY_OEM_102 */, kVK_ISO_Section};  // ANSI positions: 0x0A is the < key; iso_adjusted_key_code swaps it with kVK_ANSI_Grave for ISO keyboard types.
      result[156] = {0xE5 /* VKEY_PROCESSKEY */, -1};
      result[157] = {0xE7 /* VKEY_PACKET */, -1};
      result[158] = {0xF6 /* VKEY_ATTN */, -1};
      result[159] = {0xF7 /* VKEY_CRSEL */, -1};
      result[160] = {0xF8 /* VKEY_EXSEL */, -1};
      result[161] = {0xF9 /* VKEY_EREOF */, -1};
      result[162] = {0xFA /* VKEY_PLAY */, -1};
      result[163] = {0xFB /* VKEY_ZOOM */, -1};
      result[164] = {0xFC /* VKEY_NONAME */, -1};
      result[165] = {0xFD /* VKEY_PA1 */, -1};
      result[166] = {0xFE /* VKEY_OEM_CLEAR */, kVK_ANSI_KeypadClear};
      return result;
    }

    /**
     * @brief Portable Windows-style key code to macOS virtual key code map.
     */
    constexpr auto key_code_map = make_key_code_map();

    /**
     * @brief Resolve a portable key code to a macOS virtual key code.
     *
     * @param key_code Portable key code.
     * @return macOS virtual key code when supported.
     */
    inline std::optional<CGKeyCode> macos_key_code(KeyboardKeyCode key_code) {
      const auto position = std::ranges::lower_bound(key_code_map, key_code, {}, &KeyCodeMap::portable_key_code);

      if (position == key_code_map.end() || position->portable_key_code != key_code || position->macos_key_code < 0) {
        return std::nullopt;
      }

      return static_cast<CGKeyCode>(position->macos_key_code);
    }

    /**
     * @brief Keycode to post so the layout types the character of the mapped key position.
     *
     * macOS swaps kVK_ISO_Section and kVK_ANSI_Grave when an event's keyboard type is ISO, so the
     * map's ANSI positions are swapped back for ISO keyboard types.
     *
     * @param key macOS virtual key code from the map.
     * @param iso_keyboard Whether the event carries an ISO keyboard type.
     * @return macOS virtual key code to post.
     */
    inline CGKeyCode iso_adjusted_key_code(CGKeyCode key, bool iso_keyboard) {
      if (iso_keyboard && key == kVK_ISO_Section) {
        return kVK_ANSI_Grave;
      }
      if (iso_keyboard && key == kVK_ANSI_Grave) {
        return kVK_ISO_Section;
      }
      return key;
    }

    /**
     * @brief Whether keyboard events created from a source carry an ISO keyboard type.
     *
     * @param source CoreGraphics keyboard event source.
     * @return `true` for an ISO keyboard type.
     */
    inline bool iso_keyboard_type(CGEventSourceRef source) {
      auto keyboard_type = CGEventSourceGetKeyboardType(source);
      if (keyboard_type == 0) {
        keyboard_type = LMGetKbdType();
      }
      return KBGetLayoutType(static_cast<SInt16>(keyboard_type)) == kKeyboardISO;
    }

    /**
     * @brief macOS modifier flags split into generic and device-specific masks.
     */
    struct ModifierFlags {
      CGEventFlags generic {};  ///< Device-independent CoreGraphics modifier flag.
      CGEventFlags device {};  ///< Left/right device-specific flag.
      CGEventFlags all_devices {};  ///< All left/right device flags for this modifier.
    };

    /**
     * @brief Resolve modifier masks associated with a macOS key.
     *
     * @param key macOS virtual key code.
     * @param flags Output modifier flag masks.
     * @return `true` when the key represents a modifier.
     */
    inline bool modifier_flags_for_key(CGKeyCode key, ModifierFlags &flags) {
      switch (key) {
        case kVK_Shift:
          flags = {kCGEventFlagMaskShift, NX_DEVICELSHIFTKEYMASK, NX_DEVICELSHIFTKEYMASK | NX_DEVICERSHIFTKEYMASK};
          return true;
        case kVK_RightShift:
          flags = {kCGEventFlagMaskShift, NX_DEVICERSHIFTKEYMASK, NX_DEVICELSHIFTKEYMASK | NX_DEVICERSHIFTKEYMASK};
          return true;
        case kVK_Command:
          flags = {kCGEventFlagMaskCommand, NX_DEVICELCMDKEYMASK, NX_DEVICELCMDKEYMASK | NX_DEVICERCMDKEYMASK};
          return true;
        case kVK_RightCommand:
          flags = {kCGEventFlagMaskCommand, NX_DEVICERCMDKEYMASK, NX_DEVICELCMDKEYMASK | NX_DEVICERCMDKEYMASK};
          return true;
        case kVK_Option:
          flags = {kCGEventFlagMaskAlternate, NX_DEVICELALTKEYMASK, NX_DEVICELALTKEYMASK | NX_DEVICERALTKEYMASK};
          return true;
        case kVK_RightOption:
          flags = {kCGEventFlagMaskAlternate, NX_DEVICERALTKEYMASK, NX_DEVICELALTKEYMASK | NX_DEVICERALTKEYMASK};
          return true;
        case kVK_Control:
          flags = {kCGEventFlagMaskControl, NX_DEVICELCTLKEYMASK, NX_DEVICELCTLKEYMASK | NX_DEVICERCTLKEYMASK};
          return true;
        case kVK_RightControl:
          flags = {kCGEventFlagMaskControl, NX_DEVICERCTLKEYMASK, NX_DEVICELCTLKEYMASK | NX_DEVICERCTLKEYMASK};
          return true;
        default:
          return false;
      }
    }

    /// Keys a physical keyboard reports with the secondary-Fn flag: arrows, navigation keys, and F1 to F20.
    constexpr std::array<CGKeyCode, 30> secondary_fn_keys {
      kVK_LeftArrow,
      kVK_RightArrow,
      kVK_UpArrow,
      kVK_DownArrow,
      kVK_Home,
      kVK_End,
      kVK_PageUp,
      kVK_PageDown,
      kVK_ForwardDelete,
      kVK_Help,
      kVK_F1,
      kVK_F2,
      kVK_F3,
      kVK_F4,
      kVK_F5,
      kVK_F6,
      kVK_F7,
      kVK_F8,
      kVK_F9,
      kVK_F10,
      kVK_F11,
      kVK_F12,
      kVK_F13,
      kVK_F14,
      kVK_F15,
      kVK_F16,
      kVK_F17,
      kVK_F18,
      kVK_F19,
      kVK_F20,
    };

    /// Keys a physical keyboard reports with the numeric-pad flag: arrows and the keypad.
    constexpr std::array<CGKeyCode, 22> numeric_pad_keys {
      kVK_LeftArrow,
      kVK_RightArrow,
      kVK_UpArrow,
      kVK_DownArrow,
      kVK_ANSI_Keypad0,
      kVK_ANSI_Keypad1,
      kVK_ANSI_Keypad2,
      kVK_ANSI_Keypad3,
      kVK_ANSI_Keypad4,
      kVK_ANSI_Keypad5,
      kVK_ANSI_Keypad6,
      kVK_ANSI_Keypad7,
      kVK_ANSI_Keypad8,
      kVK_ANSI_Keypad9,
      kVK_ANSI_KeypadDecimal,
      kVK_ANSI_KeypadMultiply,
      kVK_ANSI_KeypadPlus,
      kVK_ANSI_KeypadClear,
      kVK_ANSI_KeypadDivide,
      kVK_ANSI_KeypadEnter,
      kVK_ANSI_KeypadMinus,
      kVK_ANSI_KeypadEquals,
    };

    /**
     * @brief Resolve the flags macOS attaches to a non-modifier key by itself.
     *
     * The system hotkey layer matches on these flags, so a synthetic Control+Up posted without
     * them never reaches Mission Control even though the same event reaches ordinary applications.
     *
     * @param key macOS virtual key code.
     * @return Flags to add to the posted event for this key only.
     */
    inline CGEventFlags implicit_key_flags(CGKeyCode key) {
      CGEventFlags flags {};
      if (std::ranges::find(secondary_fn_keys, key) != secondary_fn_keys.end()) {
        flags |= kCGEventFlagMaskSecondaryFn;
      }
      if (std::ranges::find(numeric_pad_keys, key) != numeric_pad_keys.end()) {
        flags |= kCGEventFlagMaskNumericPad;
      }
      return flags;
    }

    /**
     * @brief Convert a scroll-wheel slider value to logical lines per detent.
     *
     * @param scale macOS scroll-wheel scaling preference.
     * @return Logical lines represented by one wheel detent.
     */
    inline int scroll_lines_per_detent(double scale) {
      if (!std::isfinite(scale)) {
        scale = default_scrollwheel_scaling;
      }

      const auto scroll_scale = std::clamp(scale, 0.0, 1.0);
      constexpr double lines_per_scroll_scale = (default_scroll_lines_per_detent - 1.0) / default_scrollwheel_scaling;
      return std::max(1, static_cast<int>(std::ceil(1.0 + scroll_scale * lines_per_scroll_scale)));
    }

    /**
     * @brief Read the macOS scroll-wheel preference.
     *
     * @param scrollwheel_scaling Output raw scaling preference.
     * @return Logical lines represented by one wheel detent.
     */
    inline int read_scroll_lines_per_detent(double &scrollwheel_scaling) {
      double scale = default_scrollwheel_scaling;
      const auto value = CFPreferencesCopyValue(
        CFSTR("com.apple.scrollwheel.scaling"),
        kCFPreferencesAnyApplication,
        kCFPreferencesCurrentUser,
        kCFPreferencesAnyHost
      );
      if (value) {
        if (CFGetTypeID(value) == CFNumberGetTypeID()) {
          CFNumberGetValue(static_cast<CFNumberRef>(value), kCFNumberDoubleType, &scale);
        } else if (CFGetTypeID(value) == CFStringGetTypeID()) {
          scale = CFStringGetDoubleValue(static_cast<CFStringRef>(value));
        }
        CFRelease(value);
      }

      if (!std::isfinite(scale)) {
        scale = default_scrollwheel_scaling;
      }
      scrollwheel_scaling = scale;
      return scroll_lines_per_detent(scale);
    }

    /**
     * @brief Convert a high-resolution wheel delta to CoreGraphics scroll pixels.
     *
     * @param high_resolution_distance Wheel delta in high-resolution units.
     * @param pixels_per_line Pixel distance represented by one logical line.
     * @param lines_per_detent Logical lines represented by one wheel detent.
     * @return Pixel distance to send to CoreGraphics.
     */
    inline int scroll_pixels(std::int32_t high_resolution_distance, int pixels_per_line, int lines_per_detent) {
      const auto scaled_pixels = static_cast<std::int64_t>(high_resolution_distance) *
                                 std::max(1, pixels_per_line) *
                                 std::max(1, lines_per_detent);
      return static_cast<int>(scaled_pixels / wheel_delta);
    }

    /**
     * @brief Scale one absolute mouse axis into a display-sized coordinate.
     *
     * @param value Absolute coordinate in the source coordinate space.
     * @param limit Size of the source coordinate space.
     * @param display_size Size of the target display coordinate space.
     * @return Coordinate offset within the target display bounds.
     */
    inline CGFloat scale_absolute_axis(float value, std::int32_t limit, CGFloat display_size) {
      if (limit <= 0 || display_size <= 0) {
        return 0;
      }

      const auto clamped = std::clamp(value, 0.0F, static_cast<float>(limit));
      return static_cast<CGFloat>(clamped) * display_size / static_cast<CGFloat>(limit);
    }

    /**
     * @brief Convert a libvirtualhid absolute mouse event to a CoreGraphics location.
     *
     * @param event Mouse event to translate.
     * @param display_bounds Target display bounds.
     * @return CoreGraphics display location.
     */
    inline CGPoint absolute_mouse_location(const MouseEvent &event, const CGRect &display_bounds) {
      const auto x = event.has_fractional_absolute_coordinates ? event.absolute_x : static_cast<float>(event.x);
      const auto y = event.has_fractional_absolute_coordinates ? event.absolute_y : static_cast<float>(event.y);
      return CGPoint {
        display_bounds.origin.x + scale_absolute_axis(x, event.width, display_bounds.size.width),
        display_bounds.origin.y + scale_absolute_axis(y, event.height, display_bounds.size.height)
      };
    }

    /**
     * @brief Resolve a portable pointer viewport to CoreGraphics desktop bounds.
     *
     * @param viewport Consumer-selected viewport in CoreGraphics screen points, or zero dimensions for the main display.
     * @return Current CoreGraphics bounds used for mouse mapping and confinement.
     */
    /**
     * @brief Whether the last posted pointer location can stand in for a WindowServer query.
     *
     * Querying the cursor costs a WindowServer round trip on every motion event. The location the
     * backend posted itself is reused for a short while after each real read; the real cursor is
     * read again once that read is too old, or once the viewport no longer contains the location,
     * so a game warp, a local mouse move or a display change is picked up within the lifetime.
     *
     * @param has_cache Whether a location was posted before.
     * @param cached Last posted location.
     * @param bounds Current viewport bounds.
     * @param age Time since the real cursor was last read.
     * @return true to reuse the cached location.
     */
    inline bool use_cached_pointer_location(bool has_cache, CGPoint cached, CGRect bounds, std::chrono::steady_clock::duration age) {
      return has_cache && age >= std::chrono::steady_clock::duration::zero() && age < pointer_location_cache_lifetime &&
             CGRectContainsPoint(bounds, cached);
    }

    inline CGRect mouse_viewport_bounds(const PointerViewport &viewport) {
      if (viewport.width > 0 && viewport.height > 0) {
        return CGRect {
          .origin = CGPoint {
            static_cast<CGFloat>(viewport.offset_x),
            static_cast<CGFloat>(viewport.offset_y),
          },
          .size = CGSize {
            static_cast<CGFloat>(viewport.width),
            static_cast<CGFloat>(viewport.height),
          },
        };
      }

      return CGDisplayBounds(CGMainDisplayID());
    }

    /**
     * @brief Key and modifiers that type one character on the active keyboard layout.
     */
    struct LayoutKey {
      CGKeyCode key {};  ///< macOS virtual key code.
      bool shift = false;  ///< Whether the character needs Shift.
      bool option = false;  ///< Whether the character needs Option.
    };

    /**
     * @brief Characters of the active keyboard layout, each with the key needing the fewest modifiers.
     */
    using LayoutKeyMap = std::unordered_map<UniChar, LayoutKey>;

    /**
     * @brief Replace the Shift, Option and Caps Lock bits of event flags with those a layout key needs.
     *
     * @param flags Event flags to adjust.
     * @param layout_key Key that types the intended character.
     * @return Flags with only the modifiers the layout key needs among Shift, Option and Caps Lock.
     */
    inline CGEventFlags layout_key_flags(CGEventFlags flags, const LayoutKey &layout_key) {
      constexpr CGEventFlags replaced = kCGEventFlagMaskShift | kCGEventFlagMaskAlternate | kCGEventFlagMaskAlphaShift |
                                        NX_DEVICELSHIFTKEYMASK | NX_DEVICERSHIFTKEYMASK | NX_DEVICELALTKEYMASK | NX_DEVICERALTKEYMASK;
      flags &= ~replaced;
      if (layout_key.shift) {
        flags |= kCGEventFlagMaskShift | NX_DEVICELSHIFTKEYMASK;
      }
      if (layout_key.option) {
        flags |= kCGEventFlagMaskAlternate | NX_DEVICELALTKEYMASK;
      }
      return flags;
    }

    /**
     * @brief Read the character each key types on the current keyboard layout.
     *
     * Text Input Sources are only safe on the main thread, so call this there.
     *
     * @param keyboard_type Keyboard type the posted events carry, so ISO keys translate as they will be typed.
     * @return Character-to-key map, empty when the layout cannot be read.
     */
    inline std::shared_ptr<const LayoutKeyMap> build_layout_key_map(UInt32 keyboard_type) {
      auto map = std::make_shared<LayoutKeyMap>();
      const auto source = TISCopyCurrentKeyboardLayoutInputSource();
      if (!source) {
        return map;
      }

      const auto data = static_cast<CFDataRef>(TISGetInputSourceProperty(source, kTISPropertyUnicodeKeyLayoutData));
      if (data) {
        const auto layout = reinterpret_cast<const UCKeyboardLayout *>(CFDataGetBytePtr(data));
        // Fewest modifiers first: the first key found for a character is kept.
        constexpr std::array<std::pair<bool, bool>, 4> modifier_sets {{{false, false}, {true, false}, {false, true}, {true, true}}};
        for (const auto &[shift, option] : modifier_sets) {
          const UInt32 modifier_state = ((shift ? shiftKey : 0) | (option ? optionKey : 0)) >> 8;
          for (UInt16 key = 0; key < 0x80; ++key) {
            // 0x41-0x5C holds the keypad, whose characters would bypass Num Lock handling.
            if (key >= kVK_ANSI_KeypadDecimal && key <= kVK_ANSI_Keypad9) {
              continue;
            }
            UInt32 dead_key_state = 0;
            std::array<UniChar, 4> output {};
            UniCharCount length = 0;
            const auto status = UCKeyTranslate(layout, key, kUCKeyActionDown, modifier_state, keyboard_type, 0, &dead_key_state, output.size(), &length, output.data());
            // shortcut: dead-key-only characters (^ ¨ ` ~ on AZERTY) keep the attached-character path, so the
            // lock screen still mistypes them; post the dead key then Space if a password needs one.
            if (status != noErr || dead_key_state != 0 || length != 1) {
              continue;
            }
            const auto character = output[0];
            if (character < 0x20 || character == 0x7F || CFStringIsSurrogateHighCharacter(character) || CFStringIsSurrogateLowCharacter(character)) {
              continue;
            }
            map->try_emplace(character, LayoutKey {key, shift, option});
          }
        }
      }
      CFRelease(source);
      return map;
    }

    /**
     * @brief Character-to-key map of the active layout, rebuilt on the main thread at most once a second.
     */
    class KeyboardLayoutTable {
    public:
      /**
       * @brief Current map, or null before the main thread first built it.
       *
       * @return Immutable map shared with the caller.
       */
      std::shared_ptr<const LayoutKeyMap> snapshot() const {
        std::lock_guard lock {mutex_};
        return map_;
      }

      /**
       * @brief Ask the main thread to rebuild the map, unless a rebuild is queued or ran within the last second.
       *
       * Without a main queue being serviced the map stays empty, and callers keep their fallback.
       *
       * @param table Table to rebuild, kept alive until the rebuild ran.
       * @param source Keyboard event source whose keyboard type the posted events carry.
       */
      static void request_rebuild(const std::shared_ptr<KeyboardLayoutTable> &table, CGEventSourceRef source) {
        const auto now = std::chrono::steady_clock::now();
        {
          std::lock_guard lock {table->mutex_};
          if (table->rebuild_pending_ || now - table->last_rebuild_request_ < std::chrono::seconds {1}) {
            return;
          }
          table->rebuild_pending_ = true;
          table->last_rebuild_request_ = now;
        }

        struct Request {
          std::shared_ptr<KeyboardLayoutTable> table;  ///< Table to store the rebuilt map in.
          UInt32 keyboard_type;  ///< Keyboard type of the posted events.
        };

        auto keyboard_type = source ? CGEventSourceGetKeyboardType(source) : 0;
        if (keyboard_type == 0) {
          keyboard_type = LMGetKbdType();
        }
        dispatch_async_f(dispatch_get_main_queue(), new Request {table, keyboard_type}, [](void *context) {
          const std::unique_ptr<Request> request {static_cast<Request *>(context)};
          auto map = build_layout_key_map(request->keyboard_type);
          std::lock_guard lock {request->table->mutex_};
          request->table->map_ = std::move(map);
          request->table->rebuild_pending_ = false;
        });
      }

    private:
      mutable std::mutex mutex_;  ///< Guards every member.
      std::shared_ptr<const LayoutKeyMap> map_;  ///< Last map the main thread built.
      bool rebuild_pending_ = false;  ///< Whether a rebuild is queued on the main thread.
      std::chrono::steady_clock::time_point last_rebuild_request_ {};  ///< When the last rebuild was queued.
    };

    /**
     * @brief Shared macOS backend state.
     *
     * Local-event suppression on `source` is set to zero so cursor warps do not
     * discard the following click or mouse-moved events. CoreGraphics copies
     * that configuration into each event at creation time, so mouse events are
     * created after the interval is configured.
     */
    class MacosInputState {
    public:
      MacosInputState():
          source {CGEventSourceCreate(kCGEventSourceStateHIDSystemState)},
          keyboard_source {CGEventSourceCreate(kCGEventSourceStatePrivate)},
          scroll_lines_per_detent_value {read_scroll_lines_per_detent(scrollwheel_scaling)},
          last_screen_locked {screen_locked()} {
        configure_source();
        KeyboardLayoutTable::request_rebuild(layout_table, keyboard_source);
      }

      MacosInputState(const MacosInputState &) = delete;
      MacosInputState &operator=(const MacosInputState &) = delete;
      MacosInputState(MacosInputState &&) noexcept = delete;
      MacosInputState &operator=(MacosInputState &&) noexcept = delete;

      ~MacosInputState() {
        if (hid_system) {
          IOServiceClose(hid_system);
        }
        if (keyboard_source) {
          CFRelease(keyboard_source);
        }
        if (source) {
          CFRelease(source);
        }
      }

      /**
       * @brief Recreate the mouse source when the session lock state changed.
       *
       * A HID-system-state source created before the session locks (or unlocks)
       * stops moving the cursor afterwards, clicks and keyboard still work.
       * The caller must hold `source_mutex`.
       */
      void refresh_source_on_lock_change() {
        const auto now = std::chrono::steady_clock::now();
        if (now - last_lock_check < std::chrono::milliseconds {500}) {
          return;
        }
        last_lock_check = now;

        const bool locked = screen_locked();
        if (locked == last_screen_locked) {
          return;
        }

        // Keep the current source and retry on the next poll when creation fails.
        const auto refreshed_source = CGEventSourceCreate(kCGEventSourceStateHIDSystemState);
        if (!refreshed_source) {
          return;
        }
        if (source) {
          CFRelease(source);
        }
        source = refreshed_source;
        configure_source();
        last_screen_locked = locked;
      }

      /**
       * @brief Adopt the system Caps Lock state, opening the IOHIDSystem connection on first use.
       *
       * Read on every key event, so a Caps Lock toggled on a keyboard plugged into the Mac is followed.
       * Without the connection (no service or no permission) Caps Lock stays purely synthetic.
       * The caller must hold `keyboard_mutex`.
       */
      void adopt_system_caps_lock() {
        if (!hid_system_checked) {
          hid_system_checked = true;
          const io_service_t service = IOServiceGetMatchingService(MACH_PORT_NULL, IOServiceMatching(kIOHIDSystemClass));
          if (!service) {
            return;
          }
          if (IOServiceOpen(service, mach_task_self(), kIOHIDParamConnectType, &hid_system) != KERN_SUCCESS) {
            hid_system = IO_OBJECT_NULL;
          }
          IOObjectRelease(service);
        }

        bool caps_lock = false;
        if (hid_system && IOHIDGetModifierLockState(hid_system, kIOHIDCapsLockState, &caps_lock) == KERN_SUCCESS) {
          keyboard_flags = caps_lock ? (keyboard_flags | kCGEventFlagMaskAlphaShift) : (keyboard_flags & ~kCGEventFlagMaskAlphaShift);
        }
      }

      /**
       * @brief Mirror the tracked Caps Lock state to the system lock state and LED, best effort.
       *
       * The caller must hold `keyboard_mutex`.
       */
      void sync_system_caps_lock() const {
        if (hid_system) {
          static_cast<void>(IOHIDSetModifierLockState(hid_system, kIOHIDCapsLockState, (keyboard_flags & kCGEventFlagMaskAlphaShift) != 0));
        }
      }

      std::mutex source_mutex;  ///< Guards `source` replacement across mouse devices.
      CGEventSourceRef source {};  ///< Mouse/scroll source with local-event suppression disabled.
      CGEventSourceRef keyboard_source {};  ///< CoreGraphics event source for keyboard events.
      double scrollwheel_scaling = default_scrollwheel_scaling;  ///< Raw macOS scroll-wheel scaling preference.
      int scroll_lines_per_detent_value = default_scroll_lines_per_detent;  ///< Logical lines per wheel detent.
      CGEventFlags keyboard_flags {};  ///< Active modifier flags applied to mouse events.
      std::mutex keyboard_mutex;  ///< Guards shared keyboard modifier state.
      io_connect_t hid_system = IO_OBJECT_NULL;  ///< IOHIDSystem connection for the system Caps Lock state, guarded by `keyboard_mutex`.
      bool hid_system_checked = false;  ///< Whether opening `hid_system` was attempted, guarded by `keyboard_mutex`.
      std::chrono::steady_clock::time_point last_lock_check {};  ///< Last lock-state poll.
      bool last_screen_locked = false;  ///< Lock state the current `source` was created in.
      std::shared_ptr<KeyboardLayoutTable> layout_table = std::make_shared<KeyboardLayoutTable>();  ///< Character-to-key map of the active layout.

    private:
      /**
       * @brief Read the session lock state published by loginwindow.
       * @return `true` when the screen is locked.
       */
      static bool screen_locked() {
        bool locked = false;
        if (const auto session = CGSessionCopyCurrentDictionary()) {
          const auto value = static_cast<CFBooleanRef>(CFDictionaryGetValue(session, CFSTR("CGSSessionScreenIsLocked")));
          locked = value && CFBooleanGetValue(value);
          CFRelease(session);
        }
        return locked;
      }

      /**
       * @brief Disable local-event suppression on the mouse source.
       */
      void configure_source() const {
        // Each move warps the cursor. The default 250ms suppression then drops the
        // following click and mouse-moved events. The cursor image still moves.
        if (source) {
          CGEventSourceSetLocalEventsSuppressionInterval(source, 0);
        }
      }
    };

    /**
     * @brief Build the CoreGraphics event for one key transition and update the shared modifier state.
     *
     * The caller must hold `state.keyboard_mutex`.
     *
     * @param state Shared backend state whose modifier flags are read and updated.
     * @param key macOS virtual key code.
     * @param pressed Whether the key is going down.
     * @return Event ready to post, or `nullptr` when CoreGraphics cannot create one. The caller releases it.
     */
    inline CGEventRef create_keyboard_event(MacosInputState &state, CGKeyCode key, bool pressed) {
      state.adopt_system_caps_lock();
      if (key == kVK_ISO_Section || key == kVK_ANSI_Grave) {
        key = iso_adjusted_key_code(key, iso_keyboard_type(state.keyboard_source));
      }

      const auto keyboard_event = CGEventCreateKeyboardEvent(state.keyboard_source, key, pressed);
      if (!keyboard_event) {
        return nullptr;
      }

      CGEventSetIntegerValueField(keyboard_event, kCGKeyboardEventKeycode, key);

      ModifierFlags modifier_flags;
      if (key == kVK_CapsLock) {
        // Caps Lock toggles on press; the caller skips its release.
        if (pressed) {
          state.keyboard_flags ^= kCGEventFlagMaskAlphaShift;
          state.sync_system_caps_lock();
        }
        CGEventSetType(keyboard_event, kCGEventFlagsChanged);
      } else if (modifier_flags_for_key(key, modifier_flags)) {
        if (pressed) {
          state.keyboard_flags |= modifier_flags.generic | modifier_flags.device;
        } else {
          state.keyboard_flags &= ~modifier_flags.device;
          if ((state.keyboard_flags & modifier_flags.all_devices) == 0) {
            state.keyboard_flags &= ~modifier_flags.generic;
          }
        }
        CGEventSetType(keyboard_event, kCGEventFlagsChanged);
      } else {
        CGEventSetType(keyboard_event, pressed ? kCGEventKeyDown : kCGEventKeyUp);
      }

      CGEventSetFlags(keyboard_event, state.keyboard_flags | implicit_key_flags(key));
      return keyboard_event;
    }

    /**
     * @brief Character a Windows virtual key types on the US English layout.
     *
     * @param key_code Windows virtual key code.
     * @param shifted Whether Shift is held.
     * @return UTF-16 character, or no value for keys that do not type a printable character.
     */
    inline std::optional<UniChar> us_english_character(KeyboardKeyCode key_code, bool shifted) {
      if (key_code >= 0x41 && key_code <= 0x5A) {
        return static_cast<UniChar>(shifted ? key_code : key_code + 0x20);
      }
      if (key_code >= 0x30 && key_code <= 0x39) {
        constexpr std::array<UniChar, 10> shifted_digits {u')', u'!', u'@', u'#', u'$', u'%', u'^', u'&', u'*', u'('};
        return shifted ? shifted_digits[key_code - 0x30] : static_cast<UniChar>(key_code);
      }

      struct OemCharacters {
        KeyboardKeyCode key_code;  ///< Windows OEM virtual key code.
        UniChar plain;  ///< Character typed without Shift.
        UniChar shifted;  ///< Character typed with Shift.
      };

      constexpr std::array<OemCharacters, 11> oem_characters {{
        {0xBA, u';', u':'},
        {0xBB, u'=', u'+'},
        {0xBC, u',', u'<'},
        {0xBD, u'-', u'_'},
        {0xBE, u'.', u'>'},
        {0xBF, u'/', u'?'},
        {0xC0, u'`', u'~'},
        {0xDB, u'[', u'{'},
        {0xDC, u'\\', u'|'},
        {0xDD, u']', u'}'},
        {0xDE, u'\'', u'"'},
      }};
      for (const auto &entry : oem_characters) {
        if (entry.key_code == key_code) {
          return shifted ? entry.shifted : entry.plain;
        }
      }
      return std::nullopt;
    }

    /**
     * @brief Length of the next text chunk a single keyboard event can carry.
     *
     * macOS keeps only the first 20 UTF-16 units of a keyboard event's Unicode string.
     *
     * @param characters UTF-16 text.
     * @param offset Start of the chunk.
     * @return Number of units to send, never splitting a surrogate pair.
     */
    inline std::size_t unicode_chunk_length(const std::vector<UniChar> &characters, std::size_t offset) {
      constexpr std::size_t max_unicode_string_length = 20;
      auto count = std::min(max_unicode_string_length, characters.size() - offset);
      if (offset + count < characters.size() && CFStringIsSurrogateHighCharacter(characters[offset + count - 1])) {
        --count;
      }
      return count;
    }

    /**
     * @brief Length of the next text chunk, sending each character the layout can type on its own key.
     *
     * @param characters UTF-16 text.
     * @param offset Start of the chunk.
     * @param typable Whether the active layout has a key for a character.
     * @return 1 for a typable character, otherwise the run of untypable characters one event can carry.
     */
    template<typename Typable>
    std::size_t text_chunk_length(const std::vector<UniChar> &characters, std::size_t offset, Typable typable) {
      if (typable(characters[offset])) {
        return 1;
      }
      const auto count = unicode_chunk_length(characters, offset);
      for (std::size_t index = 1; index < count; ++index) {
        if (typable(characters[offset + index])) {
          return index;
        }
      }
      return count;
    }

    /**
     * @brief Backend keyboard backed by CoreGraphics keyboard events.
     */
    class MacosKeyboard final: public BackendKeyboard {
    public:
      explicit MacosKeyboard(std::shared_ptr<MacosInputState> state):
          state_ {std::move(state)} {}

      ~MacosKeyboard() override {
        static_cast<void>(close());
      }

      OperationStatus submit(const KeyboardEvent &event) override {
        using enum ErrorCode;

        if (!open_) {
          return OperationStatus::failure(device_closed, "macOS keyboard is closed");
        }

        const auto key = macos_key_code(event.key_code);
        // Caps Lock only toggles on press, so its release posts nothing.
        if (!key || (*key == kVK_CapsLock && !event.pressed)) {
          return OperationStatus::success();
        }

        if (!state_->keyboard_source) {
          return OperationStatus::failure(backend_failure, "macOS keyboard event source is unavailable");
        }

        KeyboardLayoutTable::request_rebuild(state_->layout_table, state_->keyboard_source);
        std::lock_guard lock {state_->keyboard_mutex};
        const auto keyboard_event = create_keyboard_event(*state_, *key, event.pressed);
        if (!keyboard_event) {
          return OperationStatus::failure(backend_failure, "create macOS keyboard event");
        }

        // A non-normalized key names the character to type, not a US key position: on a non-US layout
        // such as AZERTY the position would type another character, so attach the intended character.
        // Shortcuts match the key position, so leave Control, Command and Option chords untouched.
        constexpr CGEventFlags shortcut_flags = kCGEventFlagMaskControl | kCGEventFlagMaskCommand | kCGEventFlagMaskAlternate;
        if (!event.uses_normalized_key_code) {
          const auto slot = event.key_code & 0xFF;
          auto &remembered = layout_keys_[slot];
          // Held keys repeat as further presses: keep them on the first press's key, so a modifier change
          // during the repeat cannot leave that key down without a release.
          const bool repeat = event.pressed && held_[slot];
          std::optional<LayoutKey> layout_key;
          if (!event.pressed) {
            // The release goes to the key the press used, even if Shift changed in between.
            layout_key = std::exchange(remembered, std::nullopt);
            held_.reset(slot);
          } else if (repeat) {
            layout_key = remembered;
          }
          if ((state_->keyboard_flags & shortcut_flags) == 0) {
            // Caps Lock only changes letters (VK 'A'..'Z'), and Shift undoes it, as on a real US keyboard.
            const bool shift = (state_->keyboard_flags & kCGEventFlagMaskShift) != 0;
            const bool caps = (state_->keyboard_flags & kCGEventFlagMaskAlphaShift) != 0 && event.key_code >= 0x41 && event.key_code <= 0x5A;
            const auto character = us_english_character(event.key_code, shift != caps);
            if (character) {
              CGEventKeyboardSetUnicodeString(keyboard_event, 1, &*character);
            }
            // Secure fields such as the lock screen password ignore the attached character and translate
            // the keycode with the active layout, so post the key that types the character on that layout.
            if (event.pressed && !repeat && character) {
              if (const auto layout = state_->layout_table->snapshot()) {
                if (const auto found = layout->find(*character); found != layout->end()) {
                  layout_key = found->second;
                }
              }
            }
          }
          if (event.pressed) {
            remembered = layout_key;
            held_.set(slot);
          }
          if (layout_key) {
            CGEventSetIntegerValueField(keyboard_event, kCGKeyboardEventKeycode, layout_key->key);
            CGEventSetFlags(keyboard_event, layout_key_flags(CGEventGetFlags(keyboard_event), *layout_key));
          }
        }

        CGEventPost(kCGSessionEventTap, keyboard_event);
        CFRelease(keyboard_event);
        return OperationStatus::success();
      }

      OperationStatus type_text(const KeyboardTextEvent &event) override {
        using enum ErrorCode;

        if (!open_) {
          return OperationStatus::failure(device_closed, "macOS keyboard is closed");
        }
        if (event.text.empty()) {
          return OperationStatus::success();
        }

        if (!state_->keyboard_source) {
          return OperationStatus::failure(backend_failure, "macOS keyboard event source is unavailable");
        }

        const auto text = CFStringCreateWithBytes(
          kCFAllocatorDefault,
          reinterpret_cast<const UInt8 *>(event.text.data()),
          static_cast<CFIndex>(event.text.size()),
          kCFStringEncodingUTF8,
          false
        );
        if (!text) {
          return OperationStatus::failure(invalid_argument, "convert UTF-8 text for macOS keyboard input");
        }

        const auto length = CFStringGetLength(text);
        std::vector<UniChar> characters(static_cast<std::size_t>(length));
        CFStringGetCharacters(text, CFRangeMake(0, length), characters.data());
        CFRelease(text);

        KeyboardLayoutTable::request_rebuild(state_->layout_table, state_->keyboard_source);
        const auto layout = state_->layout_table->snapshot();
        const auto layout_key_for = [&layout](UniChar character) -> const LayoutKey * {
          if (!layout) {
            return nullptr;
          }
          const auto found = layout->find(character);
          return found == layout->end() ? nullptr : &found->second;
        };

        std::lock_guard lock {state_->keyboard_mutex};
        for (std::size_t offset = 0; offset < characters.size();) {
          // A typable character goes on its own key, so secure fields that ignore the attached text still get it.
          const auto *layout_key = layout_key_for(characters[offset]);
          const auto count = text_chunk_length(characters, offset, [&layout_key_for](UniChar character) {
            return layout_key_for(character) != nullptr;
          });
          const CGKeyCode key = layout_key ? layout_key->key : 0;
          const auto flags = layout_key ? layout_key_flags(state_->keyboard_flags, *layout_key) : state_->keyboard_flags;
          const auto key_down = CGEventCreateKeyboardEvent(state_->keyboard_source, key, true);
          if (!key_down) {
            return OperationStatus::failure(backend_failure, "create macOS keyboard text key-down event");
          }

          const auto key_up = CGEventCreateKeyboardEvent(state_->keyboard_source, key, false);
          if (!key_up) {
            CFRelease(key_down);
            return OperationStatus::failure(backend_failure, "create macOS keyboard text key-up event");
          }

          CGEventKeyboardSetUnicodeString(key_down, count, characters.data() + offset);
          CGEventKeyboardSetUnicodeString(key_up, count, characters.data() + offset);
          CGEventSetFlags(key_down, flags);
          CGEventSetFlags(key_up, flags);
          CGEventPost(kCGSessionEventTap, key_down);
          CGEventPost(kCGSessionEventTap, key_up);
          CFRelease(key_down);
          CFRelease(key_up);
          offset += count;
        }
        return OperationStatus::success();
      }

      OperationStatus close() override {
        open_ = false;
        return OperationStatus::success();
      }

    private:
      std::shared_ptr<MacosInputState> state_;
      std::array<std::optional<LayoutKey>, 256> layout_keys_ {};  ///< Layout key each pressed non-normalized key went to, guarded by `keyboard_mutex`.
      std::bitset<256> held_;  ///< Non-normalized keys pressed and not yet released, guarded by `keyboard_mutex`.
      bool open_ = true;
    };

    /**
     * @brief macOS mouse button metadata.
     */
    struct MacosMouseButton {
      CGMouseButton button {};  ///< CoreGraphics button code.
      std::size_t index = 0;  ///< Local button-state index.
      CGEventType down_event {};  ///< CoreGraphics down event type.
      CGEventType up_event {};  ///< CoreGraphics up event type.
    };

    /**
     * @brief CoreGraphics metadata for a mouse motion event.
     */
    struct MacosMouseMotion {
      CGMouseButton button {};  ///< CoreGraphics button associated with the motion.
      CGEventType event_type {};  ///< CoreGraphics motion event type.
    };

    /**
     * @brief Translate a portable mouse button to CoreGraphics metadata.
     *
     * @param button Portable mouse button.
     * @return CoreGraphics button metadata when supported.
     */
    inline std::optional<MacosMouseButton> macos_mouse_button(MouseButton button) {
      switch (button) {
        using enum MouseButton;

        case left:
          return MacosMouseButton {kCGMouseButtonLeft, 0, kCGEventLeftMouseDown, kCGEventLeftMouseUp};
        case right:
          return MacosMouseButton {kCGMouseButtonRight, 1, kCGEventRightMouseDown, kCGEventRightMouseUp};
        case middle:
          return MacosMouseButton {kCGMouseButtonCenter, 2, kCGEventOtherMouseDown, kCGEventOtherMouseUp};
        case side:
        case extra:
          return std::nullopt;
      }

      return std::nullopt;
    }

    /**
     * @brief Select CoreGraphics motion metadata for the currently held mouse buttons.
     *
     * @param mouse_down Local left, right, and middle button state.
     * @return Matching CoreGraphics button and motion event type.
     */
    inline MacosMouseMotion macos_mouse_motion(const std::array<bool, 3> &mouse_down) {
      if (mouse_down[0]) {
        return {kCGMouseButtonLeft, kCGEventLeftMouseDragged};
      }
      if (mouse_down[1]) {
        return {kCGMouseButtonRight, kCGEventRightMouseDragged};
      }
      if (mouse_down[2]) {
        return {kCGMouseButtonCenter, kCGEventOtherMouseDragged};
      }
      return {kCGMouseButtonLeft, kCGEventMouseMoved};
    }

    /**
     * @brief Backend mouse that creates a fresh CoreGraphics event for each submission.
     */
    class MacosMouse final: public BackendMouse {
    public:
      MacosMouse(std::shared_ptr<MacosInputState> state, const PointerViewport &viewport):
          state_ {std::move(state)},
          viewport_ {viewport} {}

      ~MacosMouse() override {
        static_cast<void>(close());
      }

      OperationStatus submit(const MouseEvent &event) override {
        using enum MouseEventKind;

        std::lock_guard lock {mutex_};
        if (!open_) {
          return OperationStatus::failure(ErrorCode::device_closed, "macOS mouse is closed");
        }
        std::lock_guard source_lock {state_->source_mutex};
        state_->refresh_source_on_lock_change();
        if (!state_->source) {
          return OperationStatus::failure(ErrorCode::backend_failure, "macOS mouse event source is unavailable");
        }

        if (event.kind == relative_motion || event.kind == absolute_motion || event.kind == button) {
          viewport_bounds_ = mouse_viewport_bounds(viewport_);
          if (viewport_bounds_.size.width < 1 || viewport_bounds_.size.height < 1) {
            return OperationStatus::failure(ErrorCode::backend_failure, "macOS mouse viewport is unavailable");
          }
        }

        switch (event.kind) {
          case relative_motion:
            return submit_relative_motion(event.x, event.y);
          case absolute_motion:
            return submit_absolute_motion(event);
          case button:
            return submit_button(event);
          case vertical_scroll:
            return submit_scroll(event.high_resolution_scroll, 0);
          case horizontal_scroll:
            return submit_scroll(0, event.high_resolution_scroll);
        }

        return OperationStatus::failure(ErrorCode::invalid_argument, "unsupported macOS mouse event kind");
      }

      OperationStatus close() override {
        std::lock_guard lock {mutex_};
        open_ = false;
        return OperationStatus::success();
      }

    private:
      CGPoint current_location() const {
        const auto snapshot_event = CGEventCreate(state_->source);
        if (!snapshot_event) {
          return viewport_bounds_.origin;
        }

        const auto current = CGEventGetLocation(snapshot_event);
        CFRelease(snapshot_event);
        return current;
      }

      /**
       * @brief Create and post a fresh native mouse event with the requested metadata.
       *
       * @param button CoreGraphics mouse button.
       * @param type Mouse movement, drag, or button event type.
       * @param raw_location Requested cursor location before display clamping.
       * @param previous_location Cursor location used to calculate movement deltas.
       * @param click_count Number of clicks in the current button sequence.
       * @return Submission status, including an event allocation failure when applicable.
       */
      OperationStatus post_mouse(
        CGMouseButton button,
        CGEventType type,
        CGPoint raw_location,
        CGPoint previous_location,
        int click_count
      ) {
        const auto location = CGPoint {
          std::clamp(raw_location.x, viewport_bounds_.origin.x, viewport_bounds_.origin.x + viewport_bounds_.size.width - 1),
          std::clamp(raw_location.y, viewport_bounds_.origin.y, viewport_bounds_.origin.y + viewport_bounds_.size.height - 1)
        };

        const auto event = CGEventCreateMouseEvent(state_->source, type, location, button);
        if (!event) {
          return OperationStatus::failure(ErrorCode::backend_failure, "create macOS mouse event");
        }

        CGEventSetIntegerValueField(event, kCGMouseEventClickState, click_count);
        CGEventSetDoubleValueField(event, kCGMouseEventDeltaX, raw_location.x - previous_location.x);
        CGEventSetDoubleValueField(event, kCGMouseEventDeltaY, raw_location.y - previous_location.y);

        {
          std::lock_guard lock {state_->keyboard_mutex};
          CGEventSetFlags(event, state_->keyboard_flags);
        }

        CGEventPost(kCGHIDEventTap, event);
        CFRelease(event);
        CGWarpMouseCursorPosition(location);
        posted_location_ = location;
        return OperationStatus::success();
      }

      /**
       * @brief Pointer location for a motion event, reusing the last posted one shortly after a real read.
       *
       * @return Current pointer location.
       */
      CGPoint motion_location() const {
        const auto now = std::chrono::steady_clock::now();
        if (posted_location_ && use_cached_pointer_location(true, *posted_location_, viewport_bounds_, now - queried_at_)) {
          return *posted_location_;
        }
        queried_at_ = now;
        return current_location();
      }

      OperationStatus submit_relative_motion(std::int32_t delta_x, std::int32_t delta_y) {
        const auto current = motion_location();
        const auto location = CGPoint {current.x + delta_x, current.y + delta_y};
        const auto motion = macos_mouse_motion(mouse_down_);
        return post_mouse(motion.button, motion.event_type, location, current, 0);
      }

      OperationStatus submit_absolute_motion(const MouseEvent &event) {
        const auto location = absolute_mouse_location(event, viewport_bounds_);
        const auto motion = macos_mouse_motion(mouse_down_);
        return post_mouse(motion.button, motion.event_type, location, motion_location(), 0);
      }

      /**
       * @brief Post a button transition and update the drag and click state on success.
       *
       * @param event Requested mouse button transition.
       * @return Submission status. A failed allocation leaves button and click state unchanged.
       */
      OperationStatus submit_button(const MouseEvent &event) {
        using enum ErrorCode;

        const auto button = macos_mouse_button(event.button);
        if (!button) {
          return OperationStatus::failure(unsupported_profile, "macOS mouse backend supports only left, middle, and right buttons");
        }

        const auto now = std::chrono::steady_clock::now();
        const auto mouse_position = current_location();
        // A press within the delay of the previous press continues the sequence; the release reports the press count.
        auto click_count = std::max(click_counts_[button->index], 1);
        if (event.pressed) {
          click_count = now < last_press_[button->index] + multi_click_delay ? click_counts_[button->index] + 1 : 1;
        }

        const auto status = post_mouse(button->button, event.pressed ? button->down_event : button->up_event, mouse_position, mouse_position, click_count);
        if (status.ok()) {
          mouse_down_[button->index] = event.pressed;
          if (event.pressed) {
            last_press_[button->index] = now;
            click_counts_[button->index] = click_count;
          }
        }
        return status;
      }

      OperationStatus submit_scroll(std::int32_t high_resolution_vertical, std::int32_t high_resolution_horizontal) const {
        const auto source_pixels_per_line = CGEventSourceGetPixelsPerLine(state_->source);
        const auto pixels_per_line = source_pixels_per_line > 0 ? static_cast<int>(source_pixels_per_line + 0.5) : 10;
        const auto vertical = scroll_pixels(high_resolution_vertical, pixels_per_line, state_->scroll_lines_per_detent_value);
        const auto horizontal = scroll_pixels(high_resolution_horizontal, pixels_per_line, state_->scroll_lines_per_detent_value);
        if (vertical == 0 && horizontal == 0) {
          return OperationStatus::success();
        }

        const auto event = CGEventCreateScrollWheelEvent(state_->source, kCGScrollEventUnitPixel, 2, vertical, horizontal);
        if (!event) {
          return OperationStatus::failure(ErrorCode::backend_failure, "create macOS scroll event");
        }

        CGEventSetIntegerValueField(event, kCGScrollWheelEventIsContinuous, 1);
        {
          std::lock_guard lock {state_->keyboard_mutex};
          CGEventSetFlags(event, state_->keyboard_flags);
        }
        CGEventPost(kCGHIDEventTap, event);
        CFRelease(event);
        return OperationStatus::success();
      }

      std::shared_ptr<MacosInputState> state_;
      PointerViewport viewport_;  ///< Requested screen geometry, with zero dimensions selecting the current main display.
      CGRect viewport_bounds_ {};  ///< CoreGraphics bounds resolved for the current mouse submission.
      std::array<bool, 3> mouse_down_ {};
      std::array<std::chrono::steady_clock::time_point, 3> last_press_ {};  ///< Last successful press per button.
      std::array<int, 3> click_counts_ {};  ///< Click count of the last successful press per button.
      std::optional<CGPoint> posted_location_;  ///< Last location this mouse posted, clamped to the viewport.
      mutable std::chrono::steady_clock::time_point queried_at_ {};  ///< Last real cursor read for motion, bounding the cache age.
      std::mutex mutex_;
      bool open_ = true;
    };

    /**
     * @brief macOS platform backend.
     */
    class MacosBackend final: public Backend {
    public:
      MacosBackend() {
        capabilities_.backend_name = "macos-virtual-hid-coregraphics";
        capabilities_.supports_virtual_hid = true;
        capabilities_.supports_gamepad = true;
        capabilities_.supports_output_reports = true;
        capabilities_.supports_keyboard = true;
        capabilities_.supports_mouse = true;
      }

      const BackendCapabilities &capabilities() const override {
        return capabilities_;
      }

      BackendGamepadCreationResult create_gamepad(DeviceId id, const CreateGamepadOptions &options) override {
        return create_macos_brokered_gamepad(id, options);
      }

      BackendKeyboardCreationResult create_keyboard(DeviceId /*id*/, const CreateKeyboardOptions &options) override {
        if (options.profile.device_type != DeviceType::keyboard) {
          return {OperationStatus::failure(ErrorCode::unsupported_profile, "device profile is not a keyboard"), nullptr};
        }
        auto state = input_state();
        if (!state->keyboard_source) {
          return {OperationStatus::failure(ErrorCode::backend_failure, "macOS keyboard event source is unavailable"), nullptr};
        }

        return {OperationStatus::success(), std::make_unique<MacosKeyboard>(std::move(state))};
      }

      BackendMouseCreationResult create_mouse(DeviceId /*id*/, const CreateMouseOptions &options) override {
        if (options.profile.device_type != DeviceType::mouse) {
          return {OperationStatus::failure(ErrorCode::unsupported_profile, "device profile is not a mouse"), nullptr};
        }
        auto state = input_state();
        if (std::lock_guard source_lock {state->source_mutex}; !state->source) {
          return {OperationStatus::failure(ErrorCode::backend_failure, "macOS mouse event source is unavailable"), nullptr};
        }

        return {OperationStatus::success(), std::make_unique<MacosMouse>(std::move(state), options.viewport)};
      }

      BackendTouchscreenCreationResult create_touchscreen(
        DeviceId /*id*/,
        const CreateTouchscreenOptions & /*options*/
      ) override {
        return {OperationStatus::failure(ErrorCode::unsupported_profile, "macOS touchscreen backend is not implemented"), nullptr};
      }

      BackendTrackpadCreationResult create_trackpad(DeviceId /*id*/, const CreateTrackpadOptions & /*options*/) override {
        return {OperationStatus::failure(ErrorCode::unsupported_profile, "macOS trackpad backend is not implemented"), nullptr};
      }

      BackendPenTabletCreationResult create_pen_tablet(
        DeviceId /*id*/,
        const CreatePenTabletOptions & /*options*/
      ) override {
        return {OperationStatus::failure(ErrorCode::unsupported_profile, "macOS pen tablet backend is not implemented"), nullptr};
      }

    private:
      std::shared_ptr<MacosInputState> input_state() {
        std::lock_guard lock {state_mutex_};
        if (!state_) {
          state_ = std::make_shared<MacosInputState>();
        }
        return state_;
      }

      BackendCapabilities capabilities_;
      std::mutex state_mutex_;
      std::shared_ptr<MacosInputState> state_;
    };

  }  // namespace macos

  std::unique_ptr<Backend> create_platform_backend() {
    return std::make_unique<macos::MacosBackend>();
  }

}  // namespace lvh::detail

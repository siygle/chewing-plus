/*
 * SPDX-FileCopyrightText: 2026 siygle
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * C ABI tests. Linked as C against libchewing-plus-core; no fcitx.
 */
#include "chewing_plus.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int failures = 0;
static chewing_plus_session *session = NULL;
static int64_t clock_ms = 1000;
static char cb_buf[2048];

static void check(int ok, const char *what) {
    printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) {
        failures++;
    }
}

static const char *app_before = "";
static int app_before_calls = 0;

/* Stands in for a frontend's surrounding-text lookup. */
static int on_preceding(void *user, char *buf, size_t cap) {
    size_t len = strlen(app_before);
    (void)user;
    app_before_calls++;
    if (len >= cap) {
        return 0;
    }
    memcpy(buf, app_before, len + 1);
    return (int)len;
}

static void on_commit(void *user, const char *utf8) {
    (void)user;
    if (!utf8) {
        return;
    }
    strncat(cb_buf, utf8, sizeof(cb_buf) - strlen(cb_buf) - 1);
}

static void tap(uint32_t key, uint32_t ascii, uint32_t mods) {
    chewing_plus_key_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.key = key;
    ev.ascii = ascii;
    ev.mods = mods;
    ev.time_ms = clock_ms;
    clock_ms += 20;
    chewing_plus_key(session, &ev);
    ev.mods = mods | CHEWING_PLUS_MOD_RELEASE;
    ev.time_ms = clock_ms;
    clock_ms += 20;
    chewing_plus_key(session, &ev);
}

static void type_text(const char *text) {
    for (; text && *text; ++text) {
        unsigned char c = (unsigned char)*text;
        if (c == ' ') {
            tap(CHEWING_PLUS_KEY_SPACE, ' ', 0);
        } else {
            tap(CHEWING_PLUS_KEY_NONE, c,
                (c >= 'A' && c <= 'Z') ? CHEWING_PLUS_MOD_SHIFT : 0);
        }
    }
}

static const char *preedit(void) {
    const char *text = chewing_plus_preedit(session, NULL, NULL, NULL);
    return text ? text : "";
}

static const char *aux(void) {
    const char *text = chewing_plus_aux(session);
    return text ? text : "";
}

static void reset(void) {
    chewing_plus_reset(session);
    chewing_plus_take_commit(session);
    cb_buf[0] = '\0';
    clock_ms += 1000;
}

static int cand_has(const char *want) {
    int n = chewing_plus_candidate_count(session);
    int i;
    for (i = 0; i < n; i++) {
        const char *text = chewing_plus_candidate(session, i);
        if (text && strcmp(text, want) == 0) {
            return 1;
        }
    }
    return 0;
}

static void dump_cands(void) {
    int n = chewing_plus_candidate_count(session);
    int i;
    fprintf(stderr, "  preedit=[%s] aux=[%s] cands=%d\n", preedit(), aux(), n);
    for (i = 0; i < n && i < 8; i++) {
        fprintf(stderr, "  cand[%d] kind=%d [%s]\n", i,
                chewing_plus_candidate_kind(session, i),
                chewing_plus_candidate(session, i));
    }
}

static const char *find_sys_path(void) {
    static char buf[1024];
    const char *env = getenv("CHEWING_TEST_DATA");
    const char *candidates[4];
    size_t i;
    candidates[0] = (env && env[0]) ? env : NULL;
    candidates[1] = getenv("CHEWING_PATH");
    candidates[2] = "/usr/share/libchewing";
    candidates[3] = "/usr/local/share/libchewing";
    for (i = 0; i < 4; i++) {
        if (!candidates[i] || !candidates[i][0]) {
            continue;
        }
        snprintf(buf, sizeof(buf), "%s/static_dict.bin", candidates[i]);
        if (access(buf, R_OK) == 0) {
            return candidates[i];
        }
    }
    return NULL;
}

static void test_calculator(void) {
    reset();
    type_text("=1+2*3");
    check(strcmp(preedit(), "[計算器] =1+2*3") == 0, "calculator preedit");
    check(chewing_plus_panel(session) == CHEWING_PLUS_PANEL_CALCULATOR,
          "calculator panel");
    check(chewing_plus_candidate_count(session) >= 1 &&
              strcmp(chewing_plus_candidate(session, 0), "7") == 0,
          "calculator result 7");
    if (strcmp(preedit(), "[計算器] =1+2*3") != 0) {
        dump_cands();
    }
    tap(CHEWING_PLUS_KEY_RETURN, 0, 0);
    check(strcmp(chewing_plus_take_commit(session), "7") == 0,
          "calculator commits 7");
    check(strcmp(cb_buf, "7") == 0, "commit callback sees 7");
}

static void test_spacing(void) {
    reset();
    type_text("su3cl3");
    check(strcmp(preedit(), "你好") == 0, "baseline 你好");
    tap(CHEWING_PLUS_KEY_NONE, 'A', CHEWING_PLUS_MOD_SHIFT);
    tap(CHEWING_PLUS_KEY_RETURN, 0, 0);
    {
        const char *got = chewing_plus_take_commit(session);
        check(strcmp(got, "你好 A") == 0, "auto space 你好 A");
        if (strcmp(got, "你好 A") != 0) {
            fprintf(stderr, "  commit=[%s]\n", got);
        }
    }
}

static void test_shortcode(void) {
    reset();
    type_text("su3cl3");
    type_text(";;");
    check(strcmp(preedit(), "你好;;") == 0, ";; keeps 你好");
    if (strcmp(preedit(), "你好;;") != 0) {
        dump_cands();
    }
    type_text("thumbsup");
    check(chewing_plus_candidate_count(session) >= 1 &&
              strcmp(chewing_plus_candidate(session, 0), "👍 :thumbsup") == 0,
          "thumbsup candidate");
    tap(CHEWING_PLUS_KEY_SPACE, ' ', 0);
    {
        const char *got = chewing_plus_take_commit(session);
        check(strcmp(got, "你好👍") == 0, "shortcode commits 你好👍");
        if (strcmp(got, "你好👍") != 0) {
            fprintf(stderr, "  commit=[%s] preedit=[%s]\n", got, preedit());
        }
    }
    reset();
    type_text("w;");
    check(strcmp(preedit(), "ㄊㄤ") == 0, "single ; stays bopomofo");
    if (strcmp(preedit(), "ㄊㄤ") != 0) {
        dump_cands();
    }
}

static void test_english(void) {
    reset();
    type_text("su3cl3");
    check(chewing_plus_toggle_english(session) == 1, "toggle English");
    check(strstr(preedit(), "[EN]") != NULL, "EN marker keeps 你好");
    type_text("github");
    check(chewing_plus_candidate_count(session) >= 1 &&
              strcmp(chewing_plus_candidate(session, 0), "GitHub") == 0,
          "github -> GitHub");
    tap(CHEWING_PLUS_KEY_SPACE, ' ', 0);
    check(strstr(preedit(), "GitHub") != NULL, "English inserted into buffer");
    tap(CHEWING_PLUS_KEY_RETURN, 0, 0);
    {
        const char *got = chewing_plus_take_commit(session);
        check(strcmp(got, "你好 GitHub ") == 0, "English commit with spacing");
        if (strcmp(got, "你好 GitHub ") != 0) {
            fprintf(stderr, "  commit=[%s] preedit=[%s]\n", got, preedit());
        }
    }

    reset();
    tap(CHEWING_PLUS_KEY_SPACE, ' ',
        CHEWING_PLUS_MOD_CTRL | CHEWING_PLUS_MOD_SHIFT);
    check(chewing_plus_panel(session) == CHEWING_PLUS_PANEL_ENGLISH,
          "Ctrl+Shift+Space opens English");
    type_text("iphone");
    tap(CHEWING_PLUS_KEY_NONE, '2', CHEWING_PLUS_MOD_CTRL);
    tap(CHEWING_PLUS_KEY_RETURN, 0, 0);
    {
        const char *got = chewing_plus_take_commit(session);
        check(strcmp(got, "iphone") == 0, "Ctrl+2 picks the typed casing");
        if (strcmp(got, "iphone") != 0) {
            fprintf(stderr, "  commit=[%s]\n", got);
            dump_cands();
        }
    }

    reset();
    type_text("su3");
    type_text("github");
    check(strstr(aux(), "GitHub") != NULL, "English hint");
    check(strstr(aux(), "Control+Shift+Space") != NULL,
          "hint names the shortcut");
    if (!strstr(aux(), "GitHub")) {
        dump_cands();
    }
    reset();
    type_text("vu0");
    check(aux()[0] == '\0', "no hint for real bopomofo");
}

/* English quick insert puts a space before the word when Chinese precedes
 * it, in the Chewing buffer or (asked of the frontend) in the application.
 * Auto spacing is off here so only this feature can add the space. */
static void english_word(const char *typed, uint32_t end_key) {
    chewing_plus_toggle_english(session);
    type_text(typed);
    tap(CHEWING_PLUS_KEY_SPACE, ' ', 0);
    if (end_key) {
        tap(end_key, 0, 0);
    }
}

static void test_english_leading_space(void) {
    const char *got;
    int calls;
    chewing_plus_set_spacing(session, 0, 0);
    chewing_plus_set_preceding_text(session, on_preceding, NULL);

    /* Chinese in the buffer: the buffer decides, the application is not asked.
     */
    reset();
    app_before = "abc";
    calls = app_before_calls;
    type_text("su3cl3");
    english_word("github", CHEWING_PLUS_KEY_RETURN);
    got = chewing_plus_take_commit(session);
    check(strcmp(got, "你好 GitHub ") == 0,
          "buffer Chinese + English: space before");
    check(app_before_calls == calls, "buffer decides: application not asked");
    if (strcmp(got, "你好 GitHub ") != 0) {
        fprintf(stderr, "  commit=[%s]\n", got);
    }

    /* English after English in the buffer: the first word's trailing space
     * is enough. */
    reset();
    type_text("su3");
    english_word("github", 0);
    english_word("linux", CHEWING_PLUS_KEY_RETURN);
    got = chewing_plus_take_commit(session);
    check(strcmp(got, "你 GitHub Linux ") == 0,
          "English after English: no double space");
    if (strcmp(got, "你 GitHub Linux ") != 0) {
        fprintf(stderr, "  commit=[%s]\n", got);
    }

    /* Empty buffer: the word is committed straight; the application says
     * what precedes. */
    reset();
    app_before = "你好";
    english_word("github", 0);
    got = chewing_plus_take_commit(session);
    check(strcmp(got, " GitHub ") == 0,
          "committed Chinese before: space before");
    if (strcmp(got, " GitHub ") != 0) {
        fprintf(stderr, "  commit=[%s]\n", got);
    }

    reset();
    app_before = "你好";
    chewing_plus_toggle_english(session);
    type_text("github");
    tap(CHEWING_PLUS_KEY_RETURN, 0,
        0); /* Return: typed text, no trailing space */
    got = chewing_plus_take_commit(session);
    check(strcmp(got, " github") == 0, "Return: space before, none after");

    reset();
    app_before = "ㄅㄆ";
    english_word("github", 0);
    check(strcmp(chewing_plus_take_commit(session), " GitHub ") == 0,
          "Bopomofo before: space before");

    {
        static const char *no_space[] = {"",       "hello ", "hello", "你好 ",
                                         "你好，", "你好。", "第5",   "(",
                                         "\n",     "\t"};
        size_t i;
        for (i = 0; i < sizeof(no_space) / sizeof(no_space[0]); i++) {
            reset();
            app_before = no_space[i];
            english_word("github", 0);
            got = chewing_plus_take_commit(session);
            check(strcmp(got, "GitHub ") == 0,
                  "no space before when preceded by non-Chinese");
            if (strcmp(got, "GitHub ") != 0) {
                fprintf(stderr, "  before=[%s] commit=[%s]\n", no_space[i],
                        got);
            }
        }
    }

    /* No surrounding text from the client: behaves as before. */
    reset();
    chewing_plus_set_preceding_text(session, NULL, NULL);
    english_word("github", 0);
    check(strcmp(chewing_plus_take_commit(session), "GitHub ") == 0,
          "no preceding-text hook: no leading space");

    /* A password field never asks. */
    chewing_plus_set_preceding_text(session, on_preceding, NULL);
    reset();
    app_before = "你好";
    calls = app_before_calls;
    chewing_plus_set_sensitive(session, 1);
    check(chewing_plus_toggle_english(session) == 0 &&
              app_before_calls == calls,
          "sensitive: English off and application not asked");
    chewing_plus_set_sensitive(session, 0);

    chewing_plus_set_preceding_text(session, NULL, NULL);
    chewing_plus_set_spacing(session, 1, 1);
    reset();
}

static void test_double_shift(void) {
    reset();
    tap(CHEWING_PLUS_KEY_SHIFT_R, 0, 0);
    tap(CHEWING_PLUS_KEY_SHIFT_R, 0, 0);
    check(chewing_plus_panel(session) == CHEWING_PLUS_PANEL_ENGLISH,
          "Right Shift x2 enters English");
    check(strstr(preedit(), "[EN]") != NULL, "Right Shift x2 preedit");
    if (chewing_plus_panel(session) != CHEWING_PLUS_PANEL_ENGLISH) {
        dump_cands();
    }
}

static void test_hint_commit(void) {
    const char *got;
    reset();
    type_text("su3github");
    check(strstr(aux(), "GitHub") != NULL, "hint names GitHub");
    tap(CHEWING_PLUS_KEY_SHIFT_R, 0, 0);
    tap(CHEWING_PLUS_KEY_SHIFT_R, 0, 0);
    check(chewing_plus_panel(session) == CHEWING_PLUS_PANEL_ENGLISH,
          "hint commit off: Right Shift x2 opens [EN]");
    reset();
    chewing_plus_set_english_hint_commit(session, 1);
    type_text("su3github");
    tap(CHEWING_PLUS_KEY_SHIFT_R, 0, 0);
    tap(CHEWING_PLUS_KEY_SHIFT_R, 0, 0);
    check(chewing_plus_panel(session) == CHEWING_PLUS_PANEL_NONE,
          "hint commit on: no [EN] panel");
    check(strstr(preedit(), "GitHub") != NULL &&
              strstr(preedit(), "你") != NULL,
          "hint commit on: GitHub replaces the reading, 你 kept");
    tap(CHEWING_PLUS_KEY_RETURN, 0, 0);
    got = chewing_plus_take_commit(session);
    check(strcmp(got, "你 GitHub ") == 0, "hint commit on: commit text");
    if (strcmp(got, "你 GitHub ") != 0) {
        fprintf(stderr, "  commit=[%s] preedit=[%s]\n", got, preedit());
    }
    reset();
    type_text("su3");
    tap(CHEWING_PLUS_KEY_SHIFT_R, 0, 0);
    tap(CHEWING_PLUS_KEY_SHIFT_R, 0, 0);
    check(chewing_plus_panel(session) == CHEWING_PLUS_PANEL_ENGLISH,
          "hint commit on, no hint: Right Shift x2 still opens [EN]");
    chewing_plus_set_english_hint_commit(session, 0);
}

static void test_suggestions(void) {
    const char *got;
    int i, found;
    chewing_plus_set_suggestions(session, 1, PLUS_PHRASES_PATH);
    reset();
    /* 中華 (ㄓㄨㄥ ㄏㄨㄚˊ: 5j/ cj86) -> 中華民國 among the suggestions */
    type_text("5j/ cj86");
    found = 0;
    for (i = 0; i < chewing_plus_suggestion_count(session); i++) {
        if (strcmp(chewing_plus_suggestion(session, i), "中華民國") == 0) {
            found = 1;
            chewing_plus_select_suggestion(session, i);
        }
    }
    check(found, "中華 suggests 中華民國");
    got = chewing_plus_take_commit(session);
    check(strcmp(got, "中華民國") == 0, "picking 中華民國 commits it");
    if (strcmp(got, "中華民國") != 0) {
        fprintf(stderr, "  commit=[%s] preedit=[%s]\n", got, preedit());
    }

    reset();
    /* ㄍㄒㄈㄘ: e v z h, one initial per syllable */
    type_text("evzh");
    check(chewing_plus_suggestion_count(session) >= 1 &&
              strcmp(chewing_plus_suggestion(session, 0), "恭喜發財") == 0,
          "ㄍㄒㄈㄘ suggests 恭喜發財");
    check(strstr(preedit(), "ㄍㄒㄈㄘ") != NULL, "preedit shows ㄍㄒㄈㄘ");
    chewing_plus_select_suggestion(session, 0);
    got = chewing_plus_take_commit(session);
    check(strcmp(got, "恭喜發財") == 0, "picking 恭喜發財 commits it");
    check(preedit()[0] == '\0', "reading cleared after the pick");

    reset();
    type_text("evzh");
    reset();
    /* ㄇㄇ (a a): two initials, default minimum 2 -> 媽媽 listed */
    type_text("aa");
    found = 0;
    for (i = 0; i < chewing_plus_suggestion_count(session); i++) {
        found |= strcmp(chewing_plus_suggestion(session, i), "媽媽") == 0;
    }
    check(found, "ㄇㄇ suggests 媽媽 (default minimum 2)");
    check(strstr(preedit(), "ㄇㄇ") != NULL, "preedit shows ㄇㄇ");
    check(chewing_plus_set_setting(session, "initials_min", "3") == 1,
          "initials_min setting");
    reset();
    type_text("aa");
    check(chewing_plus_suggestion_count(session) == 0,
          "minimum 3: two initials are not expanded");
    chewing_plus_set_setting(session, "initials_min", "1");
    reset();
    type_text("a");
    check(chewing_plus_suggestion_count(session) == 0,
          "minimum is never below 2");
    chewing_plus_set_setting(session, "initials_min", "2");
    reset();
    type_text("su3");
    check(chewing_plus_suggestion_count(session) == 0,
          "one character is not completed");

    chewing_plus_set_sensitive(session, 1);
    reset();
    type_text("evzh");
    check(chewing_plus_suggestion_count(session) == 0,
          "no suggestions while sensitive");
    chewing_plus_set_sensitive(session, 0);

    chewing_plus_set_suggestions(session, 0, NULL);
    reset();
    type_text("evzh");
    check(chewing_plus_suggestion_count(session) == 0,
          "suggestions off: nothing listed");
}

static void test_view(void) {
    chewing_plus_view v, w;
    reset();
    check(chewing_plus_get_view(NULL, &v) == 0, "get_view NULL session");
    check(chewing_plus_get_view(session, &v) == 1 && v.preedit[0] == '\0',
          "empty view");
    type_text("s");
    chewing_plus_get_view(session, &w);
    check(w.revision != v.revision && strcmp(w.preedit, "ㄋ") == 0 &&
              w.highlight_length > 0,
          "typing changes the view and its revision");
    /* A key release changes nothing on screen: same revision. */
    {
        chewing_plus_key_event ev;
        memset(&ev, 0, sizeof(ev));
        ev.ascii = 's';
        ev.mods = CHEWING_PLUS_MOD_RELEASE;
        ev.time_ms = -1;
        chewing_plus_key(session, &ev);
    }
    chewing_plus_get_view(session, &v);
    check(v.revision == w.revision, "nothing visible changed: same revision");
    type_text("u3");
    chewing_plus_get_view(session, &v);
    check(strcmp(v.preedit, "你") == 0 && v.revision != w.revision,
          "view after 你");
}

static void press(uint32_t key, uint32_t mods) {
    chewing_plus_key_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.key = key;
    ev.mods = mods;
    ev.time_ms = clock_ms;
    clock_ms += 20;
    chewing_plus_key(session, &ev);
}

static void test_ascii_mode(void) {
    const char *got;
    chewing_plus_view v;
    reset();
    check(chewing_plus_ascii_mode(session) == 0, "Chinese mode by default");
    /* Lone Left Shift does nothing until the option is on. */
    press(CHEWING_PLUS_KEY_SHIFT_L, 0);
    press(CHEWING_PLUS_KEY_SHIFT_L, CHEWING_PLUS_MOD_RELEASE);
    check(chewing_plus_ascii_mode(session) == 0, "shift toggle off by default");

    chewing_plus_set_shift_toggle(session, 1);
    type_text("su3");
    press(CHEWING_PLUS_KEY_SHIFT_L, 0);
    press(CHEWING_PLUS_KEY_SHIFT_L, CHEWING_PLUS_MOD_RELEASE);
    check(chewing_plus_ascii_mode(session) == 1, "lone Left Shift -> ASCII");
    got = chewing_plus_take_commit(session);
    check(strcmp(got, "你") == 0, "switching to ASCII commits 你");
    chewing_plus_get_view(session, &v);
    check(v.preedit[0] == '\0', "nothing left after the switch");
    {
        chewing_plus_key_event ev;
        memset(&ev, 0, sizeof(ev));
        ev.ascii = 's';
        ev.time_ms = clock_ms;
        check(chewing_plus_key(session, &ev) == 0,
              "ASCII mode passes letters to the app");
    }
    /* Shift used as a modifier is not a toggle. */
    press(CHEWING_PLUS_KEY_SHIFT_L, 0);
    {
        chewing_plus_key_event ev;
        memset(&ev, 0, sizeof(ev));
        ev.ascii = 'A';
        ev.mods = CHEWING_PLUS_MOD_SHIFT;
        ev.time_ms = clock_ms;
        chewing_plus_key(session, &ev);
    }
    press(CHEWING_PLUS_KEY_SHIFT_L, CHEWING_PLUS_MOD_RELEASE);
    check(chewing_plus_ascii_mode(session) == 1, "Shift+A does not toggle");
    /* A long hold is not a tap. */
    press(CHEWING_PLUS_KEY_SHIFT_L, 0);
    clock_ms += 900;
    press(CHEWING_PLUS_KEY_SHIFT_L, CHEWING_PLUS_MOD_RELEASE);
    check(chewing_plus_ascii_mode(session) == 1, "a long hold does not toggle");
    press(CHEWING_PLUS_KEY_SHIFT_L, 0);
    press(CHEWING_PLUS_KEY_SHIFT_L, CHEWING_PLUS_MOD_RELEASE);
    check(chewing_plus_ascii_mode(session) == 0, "tap again -> Chinese");
    chewing_plus_set_ascii_mode(session, 1);
    check(chewing_plus_ascii_mode(session) == 1, "set_ascii_mode on");
    chewing_plus_set_shift_toggle(session, 0);
    check(chewing_plus_ascii_mode(session) == 0,
          "turning the option off returns to Chinese");
}

static void test_flush_and_page(void) {
    const char *got;
    chewing_plus_view v;
    reset();
    type_text("su3cl3");
    chewing_plus_flush(session, CHEWING_PLUS_FLUSH_DEFAULT);
    got = chewing_plus_take_commit(session);
    check(strcmp(got, "你好") == 0, "flush default commits 你好");
    reset();
    type_text("su3s");
    chewing_plus_flush(session, CHEWING_PLUS_FLUSH_PREEDIT);
    got = chewing_plus_take_commit(session);
    check(strcmp(got, "你ㄋ") == 0, "flush preedit commits the text as shown");
    reset();
    type_text("su3cl3");
    chewing_plus_flush(session, CHEWING_PLUS_FLUSH_CLEAR);
    got = chewing_plus_take_commit(session);
    chewing_plus_get_view(session, &v);
    check(got[0] == '\0' && v.preedit[0] == '\0', "flush clear drops it");

    reset();
    type_text("su3");
    tap(CHEWING_PLUS_KEY_DOWN, 0, 0);
    chewing_plus_get_view(session, &v);
    if (v.candidate_count > 0) {
        const char *first = chewing_plus_candidate(session, 0);
        char before[64];
        snprintf(before, sizeof(before), "%s", first ? first : "");
        check(chewing_plus_page(session, 1) == 1, "page forward");
        first = chewing_plus_candidate(session, 0);
        check(first && strcmp(first, before) != 0, "next page differs");
        chewing_plus_page(session, 0);
        first = chewing_plus_candidate(session, 0);
        check(first && strcmp(first, before) == 0, "page back to the first");
    } else {
        check(0, "candidates for 你");
    }

    /* Ctrl+Shift+Space can be turned off for frontends with their own key. */
    reset();
    chewing_plus_set_english_combo(session, 0);
    tap(CHEWING_PLUS_KEY_SPACE, ' ',
        CHEWING_PLUS_MOD_CTRL | CHEWING_PLUS_MOD_SHIFT);
    check(chewing_plus_panel(session) != CHEWING_PLUS_PANEL_ENGLISH,
          "combo off: Ctrl+Shift+Space does not open [EN]");
    chewing_plus_set_english_combo(session, 1);
    reset();
}

static void test_settings(void) {
    chewing_plus_setting_info info;
    int i, n = chewing_plus_setting_count();
    int seen_calculator = 0;
    const char *got;
    check(n >= 15, "settings table has entries");
    for (i = 0; i < n; i++) {
        check(chewing_plus_setting_info_at(i, &info) == 1 && info.key &&
                  info.key[0] && info.default_value && info.label_zh &&
                  info.label_zh[0],
              "setting row is complete");
        if (strcmp(info.key, "calculator") == 0) {
            seen_calculator = info.type == CHEWING_PLUS_SETTING_BOOL &&
                              strcmp(info.default_value, "0") == 0;
        }
        check(strcmp(info.key, "emoji") != 0, "no emoji candidate setting");
    }
    check(seen_calculator, "calculator is a bool, off by default");
    got = chewing_plus_get_setting(session, "voice_translate");
    check(got && strcmp(got, "0") == 0, "voice translation is off by default");
    got = chewing_plus_get_setting(session, "voice_translate_to");
    check(got && strcmp(got, "en") == 0, "voice translation targets en");
    check(chewing_plus_setting_info_at(n, &info) == 0, "row past the end");

    check(chewing_plus_set_setting(session, "no_such_key", "1") == 0,
          "unknown key ignored");
    check(chewing_plus_set_setting(session, "calculator", "maybe") == 0,
          "bad bool ignored");
    check(chewing_plus_set_setting(session, "page_size", "x") == 0,
          "bad int ignored");
    check(chewing_plus_set_setting(session, "calculator", "On") == 1,
          "bool accepts On");
    got = chewing_plus_get_setting(session, "calculator");
    check(got && strcmp(got, "1") == 0, "stored as 1");
    reset();
    type_text("=");
    check(chewing_plus_panel(session) == CHEWING_PLUS_PANEL_CALCULATOR,
          "calculator on through the table");
    chewing_plus_set_setting(session, "calculator", "false");
    reset();
    type_text("=");
    check(chewing_plus_panel(session) != CHEWING_PLUS_PANEL_CALCULATOR,
          "calculator off through the table");
    check(chewing_plus_set_setting(session, "page_size", "5") == 1 &&
              strcmp(chewing_plus_get_setting(session, "page_size"), "5") == 0,
          "int setting");
    chewing_plus_set_setting(session, "page_size", "10");
    check(chewing_plus_get_setting(session, "nope") == NULL,
          "get unknown key is NULL");

    /* suggestions through the table + phrase path */
    chewing_plus_set_phrases_path(session, PLUS_PHRASES_PATH);
    chewing_plus_set_setting(session, "suggestions", "1");
    reset();
    type_text("evzh");
    check(chewing_plus_suggestion_count(session) >= 1,
          "suggestions on through the table");
    chewing_plus_set_setting(session, "suggestions", "0");
    chewing_plus_set_setting(session, "calculator", "1");
    reset();
}

static void test_fuzzy_and_live(void) {
    chewing_plus_view v;
    const char *got;
    int i, found;
    /* Toneless: ㄋㄧㄏㄠㄇㄚ then Space -> 你好嗎 */
    check(chewing_plus_set_setting(session, "fuzzy", "1") == 1, "fuzzy on");
    reset();
    type_text("sucla8");
    chewing_plus_get_view(session, &v);
    check(strstr(v.preedit, "你好") != NULL,
          "toneless ㄋㄧㄏㄠ converts at the next initial");
    tap(CHEWING_PLUS_KEY_SPACE, ' ', 0);
    tap(CHEWING_PLUS_KEY_RETURN, 0, 0);
    got = chewing_plus_take_commit(session);
    check(strcmp(got, "你好嗎") == 0, "toneless commit 你好嗎");
    if (strcmp(got, "你好嗎") != 0) {
        fprintf(stderr, "  commit=[%s] preedit=[%s]\n", got, preedit());
    }
    /* Tones still work in fuzzy mode. */
    reset();
    type_text("su3cl3");
    check(strcmp(preedit(), "你好") == 0, "fuzzy mode keeps toned typing");
    /* Toneless ㄧㄡ matches every tone; candidates rank by frequency, not
     * tone order (dictionary order put 優 first and 有 past the 40th). */
    reset();
    type_text("u.ji3");
    tap(CHEWING_PLUS_KEY_LEFT, 0, 0);
    tap(CHEWING_PLUS_KEY_LEFT, 0, 0);
    tap(CHEWING_PLUS_KEY_DOWN, 0, 0);
    got = chewing_plus_candidate(session, 0);
    check(got && strcmp(got, "有") == 0,
          "toneless ㄧㄡ candidates start with 有");
    if (!got || strcmp(got, "有") != 0) {
        dump_cands();
    }
    chewing_plus_set_setting(session, "fuzzy", "0");
    reset();
    type_text("sucl");
    check(strstr(preedit(), "你") == NULL, "fuzzy off: no conversion");

    /* Live characters: ㄋ lists 你; picking it replaces the reading. */
    chewing_plus_set_chars_path(session, PLUS_CHARS_PATH);
    chewing_plus_set_setting(session, "live_chars", "1");
    reset();
    type_text("s");
    found = 0;
    for (i = 0; i < chewing_plus_suggestion_count(session); i++) {
        found |= strcmp(chewing_plus_suggestion(session, i), "你") == 0;
    }
    check(found, "ㄋ lists 你");
    type_text("u");
    check(chewing_plus_suggestion_count(session) > 0 &&
              strcmp(chewing_plus_suggestion(session, 0), "你") == 0,
          "ㄋㄧ lists 你 first");
    reset();
    type_text("su3s");
    for (i = 0; i < chewing_plus_suggestion_count(session); i++) {
        if (strcmp(chewing_plus_suggestion(session, i), "你") == 0) {
            chewing_plus_select_suggestion(session, i);
            break;
        }
    }
    got = chewing_plus_take_commit(session);
    check(strcmp(got, "你你") == 0, "picking keeps the buffer: 你 + 你");
    /* Off: nothing listed for a lone ㄋ. */
    chewing_plus_set_setting(session, "live_chars", "0");
    reset();
    type_text("s");
    check(chewing_plus_suggestion_count(session) == 0, "live chars off");

    /* Everything on together: toneless typing must not eat initials or the
     * English hint (it converts each initial to a character as it goes). */
    chewing_plus_set_setting(session, "fuzzy", "1");
    chewing_plus_set_setting(session, "live_chars", "1");
    chewing_plus_set_setting(session, "suggestions", "1");
    reset();
    type_text("su3evzh");
    check(strcmp(preedit(), "你ㄍㄒㄈㄘ") == 0,
          "toneless + initials: preedit shows 你ㄍㄒㄈㄘ");
    chewing_plus_select_suggestion(session, 0);
    got = chewing_plus_take_commit(session);
    check(strcmp(got, "你恭喜發財") == 0, "toneless + initials: 你恭喜發財");
    if (strcmp(got, "你恭喜發財") != 0) {
        fprintf(stderr, "  commit=[%s]\n", got);
    }
    chewing_plus_set_english_hint_commit(session, 1);
    reset();
    type_text("su3github");
    chewing_plus_toggle_english(session);
    check(strcmp(preedit(), "你 GitHub ") == 0,
          "toneless + English hint: 你 GitHub");
    chewing_plus_set_english_hint_commit(session, 0);
    chewing_plus_set_setting(session, "suggestions", "0");
    chewing_plus_set_setting(session, "fuzzy", "0");
    chewing_plus_set_setting(session, "live_chars", "0");
    reset();
}

static void test_fuzzy_user_dict(const char *sys) {
    char tmpl[] = "/tmp/chewing-plus-fuzzy-ud-XXXXXX";
    char *dir = mkdtemp(tmpl);
    char v4[256];
    char csv[256];
    FILE *f;
    chewing_plus_session *saved = session;
    chewing_plus_session *ud_session;
    if (!dir) {
        check(0, "fuzzy user dict temp dir");
        return;
    }
    snprintf(v4, sizeof(v4), "%s/v4", dir);
    snprintf(csv, sizeof(csv), "%s/v4/user_dict.csv", dir);
    check(mkdir(v4, 0700) == 0, "fuzzy user dict v4 dir");
    f = fopen(csv, "w");
    if (f) {
        fputs("設備,ㄕㄜˋ ㄅㄟˋ,0\n"
              "設定,ㄕㄜˋ ㄉㄧㄥˋ,0\n"
              "設計,ㄕㄜˋ ㄐㄧˋ,0\n",
              f);
        fclose(f);
    }
    ud_session = chewing_plus_new(sys, dir);
    check(ud_session != NULL, "fuzzy user dict session");
    if (ud_session) {
        session = ud_session;
        check(strcmp(chewing_plus_get_setting(session, "fuzzy"), "1") == 0,
              "fuzzy user dict starts with fuzzy on");
        type_text("gk4");
        check(strcmp(preedit(), "社") == 0,
              "fuzzy user dict: ㄕㄜˋ stays single char, not 設計");
        if (strcmp(preedit(), "社") != 0) {
            fprintf(stderr, "  preedit=[%s]\n", preedit());
        }
        tap(CHEWING_PLUS_KEY_DOWN, 0, 0);
        check(cand_has("社") && cand_has("設"),
              "fuzzy user dict: ㄕㄜˋ candidates remain single chars");
        session = saved;
        chewing_plus_free(ud_session);
    }
}

static void test_sensitive(void) {
    reset();
    chewing_plus_set_sensitive(session, 1);
    check(chewing_plus_sensitive(session) == 1, "sensitive flag");
    type_text("=");
    check(strstr(preedit(), "計算器") == NULL,
          "no calculator in a password field");
    check(chewing_plus_panel(session) == CHEWING_PLUS_PANEL_NONE,
          "no Plus panel while sensitive");
    check(chewing_plus_toggle_english(session) == 0,
          "English toggle disabled while sensitive");
    chewing_plus_insert_text(session, "hello");
    check(chewing_plus_take_commit(session)[0] == '\0',
          "dictation insert disabled while sensitive");
    tap(CHEWING_PLUS_KEY_SHIFT_R, 0, 0);
    tap(CHEWING_PLUS_KEY_SHIFT_R, 0, 0);
    check(chewing_plus_panel(session) == CHEWING_PLUS_PANEL_NONE,
          "double-tap Shift disabled while sensitive");

    chewing_plus_set_sensitive(session, 0);
    reset();
    chewing_plus_insert_text(session, "你好A");
    {
        const char *got = chewing_plus_take_commit(session);
        check(strcmp(got, "你好 A") == 0, "spacing returns when not sensitive");
        if (strcmp(got, "你好 A") != 0) {
            fprintf(stderr, "  commit=[%s]\n", got);
        }
    }

    /* A sentence with spaces (an English translation) is committed whole,
     * together with the composition in front of it. */
    reset();
    type_text("su3cl3");
    chewing_plus_insert_text(session, "Nice weather today.");
    {
        const char *got = chewing_plus_take_commit(session);
        check(strstr(got, "Nice weather today.") != NULL &&
                  strncmp(got, "你好", strlen("你好")) == 0,
              "a sentence is committed whole after the composition");
        if (!strstr(got, "Nice weather today.")) {
            fprintf(stderr, "  commit=[%s]\n", got);
        }
        check(preedit()[0] == '\0', "nothing left in the buffer");
    }
}

static void test_adaptive_and_shift_pick(const char *sys) {
    char dir_tmpl[] = "/tmp/chewing-plus-adapt-XXXXXX";
    char *dir = mkdtemp(dir_tmpl);
    char usage_path[512];
    char user_phrases_path[512];
    char v4[512];
    char csv[512];
    FILE *f;
    chewing_plus_session *saved = session;
    chewing_plus_session *s1 = NULL;
    chewing_plus_session *s2 = NULL;
    chewing_plus_key_event ev;
    int i, pick_idx = -1;
    char picked[128] = "";
    const char *got;

    if (!dir) {
        check(0, "adaptive temp dir");
        return;
    }
    snprintf(usage_path, sizeof(usage_path), "%s/plus-usage.tsv", dir);
    snprintf(user_phrases_path, sizeof(user_phrases_path),
             "%s/plus-phrases-user.txt", dir);
    snprintf(v4, sizeof(v4), "%s/v4", dir);
    snprintf(csv, sizeof(csv), "%s/v4/user_dict.csv", dir);
    mkdir(v4, 0700);
    f = fopen(csv, "w");
    if (f) {
        fputs("超酷新詞,ㄔㄠ ㄎㄨˋ ㄒㄧㄣ ㄘˊ,0\n", f);
        fclose(f);
    }
    f = fopen(user_phrases_path, "w");
    if (f) {
        fputs("提示詞工程\tㄊㄧˊ ㄕˋ ㄘˊ ㄍㄨㄥ ㄔㄥˊ\n", f);
        fclose(f);
    }

    s1 = chewing_plus_new(sys, dir);
    check(s1 != NULL, "adaptive session 1");
    if (!s1) {
        return;
    }
    session = s1;
    check(strcmp(chewing_plus_get_setting(s1, "adaptive_suggestions"), "1") ==
              0,
          "adaptive_suggestions defaults to 1");
    chewing_plus_set_setting(s1, "fuzzy", "0");
    chewing_plus_set_phrases_path(s1, PLUS_PHRASES_PATH);
    chewing_plus_set_user_phrases_path(s1, user_phrases_path);
    chewing_plus_set_usage_path(s1, usage_path);
    chewing_plus_set_setting(s1, "suggestions", "1");

    /* 1. Legacy setter syncs settings map. */
    chewing_plus_set_calculator(s1, 0);
    check(strcmp(chewing_plus_get_setting(s1, "calculator"), "0") == 0,
          "legacy setter updates get_setting");
    chewing_plus_set_calculator(s1, 1);
    check(strcmp(chewing_plus_get_setting(s1, "calculator"), "1") == 0,
          "legacy setter updates get_setting back to 1");

    /* 2. Imported libchewing user phrase + user overlay appear in initials. */
    reset();
    type_text("tdvh"); /* ㄔㄎㄒㄘ -> 超酷新詞 */
    check(chewing_plus_suggestion_count(s1) >= 1 &&
              strcmp(chewing_plus_suggestion(s1, 0), "超酷新詞") == 0,
          "libchewing userphrase imported into initials suggestions");
    /* Core Shift+1 picks suggestion directly via chewing_plus_key(). */
    memset(&ev, 0, sizeof(ev));
    ev.keycode = 10; /* X11 digit 1 */
    ev.ascii = '!';
    ev.mods = CHEWING_PLUS_MOD_SHIFT;
    ev.time_ms = clock_ms;
    clock_ms += 20;
    check(chewing_plus_key(s1, &ev) == 1, "core handles Shift+1 suggestion");
    got = chewing_plus_take_commit(s1);
    check(strcmp(got, "超酷新詞") == 0, "Shift+1 commits 超酷新詞");

    reset();
    type_text("wghet"); /* ㄊㄕㄘㄍㄔ -> 提示詞工程 */
    check(chewing_plus_suggestion_count(s1) >= 1 &&
              strcmp(chewing_plus_suggestion(s1, 0), "提示詞工程") == 0,
          "user phrase overlay expands 提示詞工程");

    /* 3. Adaptive ranking: pick a non-first 中華 completion via Shift+N. */
    reset();
    type_text("5j/ cj86"); /* ㄓㄨㄥ ㄏㄨㄚˊ -> 中華 */
    check(chewing_plus_suggestion_count(s1) >= 2 &&
              strcmp(chewing_plus_suggestion(s1, 0), "中華民國") == 0,
          "中華 starts with 中華民國");
    for (i = 1; i < chewing_plus_suggestion_count(s1); i++) {
        const char *cand = chewing_plus_suggestion(s1, i);
        if (cand && strcmp(cand, "中華民國") != 0) {
            pick_idx = i;
            snprintf(picked, sizeof(picked), "%s", cand);
            break;
        }
    }
    check(pick_idx >= 1, "found second 中華 suggestion to boost");
    if (pick_idx >= 1) {
        memset(&ev, 0, sizeof(ev));
        ev.keycode = 10 + pick_idx;
        ev.mods = CHEWING_PLUS_MOD_SHIFT;
        ev.time_ms = clock_ms;
        clock_ms += 20;
        check(chewing_plus_key(s1, &ev) == 1, "Shift+N picks non-first item");
        got = chewing_plus_take_commit(s1);
        check(strcmp(got, picked) == 0, "Shift+N commits picked phrase");

        /* Immediately ranks #1 on next query. */
        reset();
        type_text("5j/ cj86");
        check(chewing_plus_suggestion_count(s1) >= 1 &&
                  strcmp(chewing_plus_suggestion(s1, 0), picked) == 0,
              "picked phrase promoted to #1 immediately");

        /* Turning adaptive_suggestions off reverts to static order. */
        chewing_plus_set_setting(s1, "adaptive_suggestions", "0");
        check(chewing_plus_suggestion_count(s1) >= 1 &&
                  strcmp(chewing_plus_suggestion(s1, 0), "中華民國") == 0,
              "adaptive off reverts to static order");
        chewing_plus_set_setting(s1, "adaptive_suggestions", "1");
        check(chewing_plus_suggestion_count(s1) >= 1 &&
                  strcmp(chewing_plus_suggestion(s1, 0), picked) == 0,
              "adaptive back on restores promoted phrase");
    }

    /* 4. Sensitive mode never records usage. */
    chewing_plus_set_sensitive(s1, 1);
    reset();
    type_text("su3cl3");
    tap(CHEWING_PLUS_KEY_RETURN, 0, 0);
    chewing_plus_set_sensitive(s1, 0);

    /* Flush and free session 1; verify persistence in session 2. */
    chewing_plus_flush(s1, CHEWING_PLUS_FLUSH_CLEAR);
    chewing_plus_free(s1);

    /* Confirm sensitive commit ("你好") was NOT written to plus-usage.tsv. */
    {
        char buf[4096] = "";
        f = fopen(usage_path, "r");
        if (f) {
            size_t nread = fread(buf, 1, sizeof(buf) - 1, f);
            buf[nread] = '\0';
            fclose(f);
        }
        check(strstr(buf, "\t你好\t") == NULL,
              "sensitive mode commit not persisted to usage file");
    }

    s2 = chewing_plus_new(sys, dir);
    check(s2 != NULL, "adaptive session 2");
    if (s2) {
        session = s2;
        chewing_plus_set_setting(s2, "fuzzy", "0");
        chewing_plus_set_phrases_path(s2, PLUS_PHRASES_PATH);
        chewing_plus_set_usage_path(s2, usage_path);
        chewing_plus_set_setting(s2, "suggestions", "1");
        reset();
        type_text("5j/ cj86");
        check(picked[0] && chewing_plus_suggestion_count(s2) >= 1 &&
                  strcmp(chewing_plus_suggestion(s2, 0), picked) == 0,
              "promoted phrase persists across sessions");
        chewing_plus_clear_usage(s2);
        check(chewing_plus_suggestion_count(s2) >= 1 &&
                  strcmp(chewing_plus_suggestion(s2, 0), "中華民國") == 0,
              "clear_usage resets order to static");
        chewing_plus_free(s2);
    }
    session = saved;
}

/* Paste while composing commits the composition and leaves the key to the
 * application, so the pasted text lands after it (「, paste, 」). */
static int tap_paste(uint32_t key, uint32_t ascii, uint32_t mods) {
    chewing_plus_key_event ev;
    int consumed;
    memset(&ev, 0, sizeof(ev));
    ev.key = key;
    ev.ascii = ascii;
    ev.mods = mods;
    ev.time_ms = clock_ms;
    clock_ms += 20;
    consumed = chewing_plus_key(session, &ev);
    ev.mods = mods | CHEWING_PLUS_MOD_RELEASE;
    ev.time_ms = clock_ms;
    clock_ms += 20;
    chewing_plus_key(session, &ev);
    return consumed;
}

static void test_paste_commits(void) {
    const char *got;
    /* Paste on its own: with bracket_commit off, 「 stays composing. */
    chewing_plus_set_setting(session, "bracket_commit", "0");
    reset();
    type_text("[");
    check(strcmp(preedit(), "「") == 0, "[ composes 「");
    check(tap_paste(CHEWING_PLUS_KEY_NONE, 'v', CHEWING_PLUS_MOD_CTRL) == 0,
          "Ctrl+V goes to the application");
    got = chewing_plus_take_commit(session);
    check(strcmp(got, "「") == 0, "Ctrl+V commits 「 first");
    check(preedit()[0] == '\0', "Ctrl+V leaves the buffer empty");

    reset();
    type_text("su3[");
    check(tap_paste(CHEWING_PLUS_KEY_NONE, 'V',
                    CHEWING_PLUS_MOD_CTRL | CHEWING_PLUS_MOD_SHIFT) == 0,
          "Ctrl+Shift+V goes to the application");
    check(strcmp(chewing_plus_take_commit(session), "你「") == 0,
          "Ctrl+Shift+V commits the whole buffer");

    reset();
    type_text("[");
    check(tap_paste(CHEWING_PLUS_KEY_INSERT, 0, CHEWING_PLUS_MOD_SHIFT) == 0,
          "Shift+Insert goes to the application");
    check(strcmp(chewing_plus_take_commit(session), "「") == 0,
          "Shift+Insert commits 「 first");

    /* Chinese in the buffer: committed as its default choice. */
    reset();
    type_text("su3");
    check(tap_paste(CHEWING_PLUS_KEY_NONE, 'v', CHEWING_PLUS_MOD_CTRL) == 0 &&
              strcmp(chewing_plus_take_commit(session), "你") == 0,
          "Ctrl+V commits Chinese in the buffer");

    /* Empty buffer: nothing committed, key passes through. */
    reset();
    check(tap_paste(CHEWING_PLUS_KEY_NONE, 'v', CHEWING_PLUS_MOD_CTRL) == 0 &&
              chewing_plus_take_commit(session)[0] == '\0',
          "Ctrl+V on an empty buffer commits nothing");

    /* Plain v is still a Bopomofo key. */
    reset();
    check(tap_paste(CHEWING_PLUS_KEY_NONE, 'v', 0) == 1,
          "v without Ctrl is typed");
    chewing_plus_set_setting(session, "bracket_commit", "1");
    reset();
}

/* An opening bracket at the end of the composition commits it at once, so
 * the application holds 「 before anything is pasted (any paste path,
 * including ones that bypass the input method). */
static void test_bracket_commit(void) {
    const char *got;
    check(strcmp(chewing_plus_get_setting(session, "bracket_commit"), "1") == 0,
          "bracket_commit is on by default");

    reset();
    type_text("[");
    got = chewing_plus_take_commit(session);
    check(strcmp(got, "「") == 0, "[ commits 「 at once");
    check(preedit()[0] == '\0', "nothing left composing after 「");

    /* Chinese before the bracket goes with it. */
    reset();
    type_text("su3[");
    got = chewing_plus_take_commit(session);
    check(strcmp(got, "你「") == 0, "你「 committed together");
    if (strcmp(got, "你「") != 0) {
        fprintf(stderr, "  commit=[%s] preedit=[%s]\n", got, preedit());
    }

    /* Typing after 「 composes normally; the closing bracket does not
     * commit early. */
    reset();
    type_text("[");
    chewing_plus_take_commit(session);
    type_text("su3]");
    check(chewing_plus_take_commit(session)[0] == '\0',
          "」 does not commit by itself");
    check(strcmp(preedit(), "你」") == 0, "你」 stays composing");

    /* Bracket typed in the middle of the buffer: keep editing. */
    reset();
    type_text("su3cl3");
    tap(CHEWING_PLUS_KEY_LEFT, 0, 0);
    type_text("[");
    check(chewing_plus_take_commit(session)[0] == '\0',
          "bracket mid-buffer does not commit");
    check(strcmp(preedit(), "你「好") == 0, "你「好 stays composing");

    /* Off: 「 stays in the composition as before. */
    chewing_plus_set_setting(session, "bracket_commit", "0");
    reset();
    type_text("[");
    check(chewing_plus_take_commit(session)[0] == '\0' &&
              strcmp(preedit(), "「") == 0,
          "bracket_commit off: 「 keeps composing");
    chewing_plus_set_setting(session, "bracket_commit", "1");

    /* Password fields keep the old behavior. */
    chewing_plus_set_sensitive(session, 1);
    reset();
    type_text("[");
    check(chewing_plus_take_commit(session)[0] == '\0',
          "sensitive field: no early commit");
    chewing_plus_set_sensitive(session, 0);
    reset();
}

static void test_candidate_highlight(void) {
    chewing_plus_view v;
    reset();
    type_text("su3cl3"); /* 你好 */
    check(chewing_plus_get_view(session, &v) == 1 && v.highlight_length == 0,
          "no highlight while composing without bopomofo");

    /* First Down at end of 你好 selects 2-char phrase 你好 (6 UTF-8 bytes). */
    tap(CHEWING_PLUS_KEY_DOWN, 0, 0);
    check(chewing_plus_get_view(session, &v) == 1 && v.candidate_count > 0 &&
              v.highlight_start == 0 && v.highlight_length == strlen("你好"),
          "candidate highlight covers 2-char target phrase 你好");

    /* Second Down shrinks to 1-char target 好 (bytes 3..6). */
    tap(CHEWING_PLUS_KEY_DOWN, 0, 0);
    check(chewing_plus_get_view(session, &v) == 1 && v.candidate_count > 0 &&
              v.highlight_start == strlen("你") &&
              v.highlight_length == strlen("好"),
          "candidate highlight shrinks to 1-char target 好");

    /* Esc closes candidates and clears highlight. */
    tap(CHEWING_PLUS_KEY_ESCAPE, 0, 0);
    check(chewing_plus_get_view(session, &v) == 1 && v.candidate_count == 0 &&
              v.highlight_length == 0,
          "Esc clears candidate highlight");

    /* Cursor left onto 你, open candidates: highlights 你 (bytes 0..3). */
    tap(CHEWING_PLUS_KEY_LEFT, 0, 0);
    tap(CHEWING_PLUS_KEY_LEFT, 0, 0);
    tap(CHEWING_PLUS_KEY_DOWN, 0, 0);
    check(chewing_plus_get_view(session, &v) == 1 && v.candidate_count > 0 &&
              v.highlight_start == 0 && v.highlight_length == strlen("你"),
          "candidate highlight tracks moved cursor onto 你");
    reset();
}

static void test_candidate_adaptive_ranking(const char *sys) {
    char dir_tmpl[] = "/tmp/chewing-plus-candrank-XXXXXX";
    char *dir = mkdtemp(dir_tmpl);
    chewing_plus_session *saved = session;
    chewing_plus_session *s = NULL;
    int i, orig_idx = -1, new_idx = -1;
    char target[32] = "";

    if (!dir) {
        check(0, "candrank temp dir");
        return;
    }
    s = chewing_plus_new(sys, dir);
    check(s != NULL, "candrank session");
    if (!s) {
        return;
    }
    session = s;
    chewing_plus_set_setting(s, "fuzzy", "0");
    chewing_plus_set_setting(s, "live_chars", "0");

    /* Open candidates for ㄋㄧˇ and pick a non-first candidate (e.g. 妳/擬). */
    reset();
    type_text("su3");
    tap(CHEWING_PLUS_KEY_DOWN, 0, 0);
    check(chewing_plus_candidate_count(s) >= 2,
          "ㄋㄧˇ has multiple candidates");
    for (i = 1; i < chewing_plus_candidate_count(s); i++) {
        const char *c = chewing_plus_candidate(s, i);
        if (c && c[0]) {
            orig_idx = i;
            snprintf(target, sizeof(target), "%s", c);
            break;
        }
    }
    check(orig_idx >= 1, "found non-first candidate to learn");
    if (orig_idx >= 1) {
        /* Pick and commit the candidate a few times to build user history. */
        int round;
        for (round = 0; round < 3; round++) {
            int pick = -1;
            reset();
            type_text("su3");
            tap(CHEWING_PLUS_KEY_DOWN, 0, 0);
            for (i = 0; i < chewing_plus_candidate_count(s); i++) {
                const char *c = chewing_plus_candidate(s, i);
                if (c && strcmp(c, target) == 0) {
                    pick = i;
                    break;
                }
            }
            if (pick >= 0) {
                chewing_plus_select(s, pick);
            }
            tap(CHEWING_PLUS_KEY_RETURN, 0, 0);
            (void)chewing_plus_take_commit(s);
        }

        /* With adaptive_suggestions on, the learned candidate moves to #1. */
        reset();
        type_text("su3");
        tap(CHEWING_PLUS_KEY_DOWN, 0, 0);
        for (i = 0; i < chewing_plus_candidate_count(s); i++) {
            const char *c = chewing_plus_candidate(s, i);
            if (c && strcmp(c, target) == 0) {
                new_idx = i;
                break;
            }
        }
        check(new_idx == 0, "learned candidate ranks #1 in candidate list");

        /* Turning adaptive_suggestions off stops sorting candidates by history.
         */
        chewing_plus_set_setting(s, "adaptive_suggestions", "0");
        reset();
        type_text("su3");
        tap(CHEWING_PLUS_KEY_DOWN, 0, 0);
        check(chewing_plus_candidate_count(s) > 0 &&
                  strcmp(chewing_plus_candidate(s, 0), target) != 0,
              "adaptive off reverts candidate list to static order");
    }

    chewing_plus_free(s);
    session = saved;
}

static void test_candidate_paging_deep_and_symbol(const char *sys) {
    char dir_tmpl[] = "/tmp/chewing-plus-deeppage-XXXXXX";
    char *dir = mkdtemp(dir_tmpl);
    chewing_plus_session *saved = session;
    chewing_plus_session *s = NULL;
    char page0_first[32] = "";
    char page55_pick[32] = "";
    char sym_page0[32] = "";
    int i;

    if (!dir) {
        check(0, "deeppage temp dir");
        return;
    }
    s = chewing_plus_new(sys, dir);
    check(s != NULL, "deeppage session");
    if (!s) {
        return;
    }
    session = s;
    chewing_plus_set_setting(s, "fuzzy", "1");
    chewing_plus_set_setting(s, "adaptive_suggestions", "1");
    chewing_plus_set_setting(s, "live_chars", "0");

    /* Seed usage history so adaptive candidate re-ranking runs. */
    reset();
    type_text("u ");
    tap(CHEWING_PLUS_KEY_RETURN, 0, 0);
    (void)chewing_plus_take_commit(s);

    /* Open candidates for a lone non-standalone initial ㄍ (>500 candidates
     * via FuzzyPartialPrefix fallback) by typing ㄍ<Space>. */
    reset();
    type_text("e ");
    tap(CHEWING_PLUS_KEY_DOWN, 0, 0);
    check(chewing_plus_candidate_count(s) == 10, "ㄍ page 0 has 10 candidates");
    if (chewing_plus_candidate_count(s) > 0) {
        snprintf(page0_first, sizeof(page0_first), "%s",
                 chewing_plus_candidate(s, 0));
    }

    /* Page past index 500 (55 pages forward): must stay non-empty. */
    for (i = 0; i < 55; i++) {
        if (i % 2 == 0) {
            check(chewing_plus_page(s, 1) == 1, "deep page forward via API");
        } else {
            tap(CHEWING_PLUS_KEY_PAGE_DOWN, 0, 0);
        }
    }
    check(chewing_plus_candidate_count(s) >= 3,
          "page 55 (>500th candidate) still has candidates");
    if (chewing_plus_candidate_count(s) >= 3) {
        snprintf(page55_pick, sizeof(page55_pick), "%s",
                 chewing_plus_candidate(s, 2));
        check(strcmp(page55_pick, page0_first) != 0,
              "page 55 candidate differs from page 0");
    }

    /* No-op set_sensitive(0) (called on every key event by fcitx5/IBus)
     * must not reset the virtual page back to page 0. */
    chewing_plus_set_sensitive(s, 0);
    check(chewing_plus_candidate_count(s) >= 3 &&
              strcmp(chewing_plus_candidate(s, 2), page55_pick) == 0,
          "no-op set_sensitive preserves current candidate page");

    /* Pick candidate #3 (index 2) on page 55 via digit key '3'. */
    tap(CHEWING_PLUS_KEY_NONE, '3', 0);
    check(chewing_plus_candidate_count(s) == 0,
          "picking on page 55 closes candidate list");
    check(strcmp(preedit(), page55_pick) == 0,
          "picking on page 55 selects the exact candidate from page 55");

    /* Page up from page 0 wraps to last page, then page down wraps to page 0.
     */
    reset();
    type_text("e ");
    tap(CHEWING_PLUS_KEY_DOWN, 0, 0);
    tap(CHEWING_PLUS_KEY_PAGE_UP, 0, 0);
    check(chewing_plus_candidate_count(s) > 0 &&
              strcmp(chewing_plus_candidate(s, 0), page0_first) != 0,
          "PageUp from page 0 wraps to last page");
    tap(CHEWING_PLUS_KEY_PAGE_DOWN, 0, 0);
    check(chewing_plus_candidate_count(s) > 0 &&
              strcmp(chewing_plus_candidate(s, 0), page0_first) == 0,
          "PageDown from last page wraps back to page 0");

    /* Symbol menu (`) virtual paging and selection on page 1. */
    reset();
    tap(CHEWING_PLUS_KEY_NONE, '`', 0);
    check(chewing_plus_candidate_count(s) > 0, "symbol menu opens");
    if (chewing_plus_candidate_count(s) > 0) {
        snprintf(sym_page0, sizeof(sym_page0), "%s",
                 chewing_plus_candidate(s, 0));
        tap(CHEWING_PLUS_KEY_PAGE_DOWN, 0, 0);
        check(chewing_plus_candidate_count(s) > 0 &&
                  strcmp(chewing_plus_candidate(s, 0), sym_page0) != 0,
              "symbol menu PageDown advances to page 1");
        tap(CHEWING_PLUS_KEY_NONE, '1', 0);
        /* Either entered a level-2 submenu or inserted a symbol; either way
         * page 0 of the old menu is no longer showing. */
        check(chewing_plus_candidate_count(s) == 0 ||
                  strcmp(chewing_plus_candidate(s, 0), sym_page0) != 0,
              "symbol menu selection on page 1 takes effect");
    }

    chewing_plus_free(s);
    session = saved;
}

static void test_exact_syllable_and_modern_phrases(const char *sys) {
    char dir_tmpl[] = "/tmp/chewing-plus-exact-XXXXXX";
    char *dir = mkdtemp(dir_tmpl);
    chewing_plus_session *saved = session;
    chewing_plus_session *s = NULL;

    if (!dir) {
        check(0, "exact temp dir");
        return;
    }
    s = chewing_plus_new(sys, dir);
    check(s != NULL, "exact session");
    if (!s) {
        return;
    }
    session = s;
    chewing_plus_set_chars_path(s, PLUS_CHARS_PATH);
    chewing_plus_set_setting(s, "fuzzy", "1");
    chewing_plus_set_setting(s, "adaptive_suggestions", "1");

    /* 1. Toneless ㄊㄞㄐㄧㄉㄧㄢ -> 台積電 (not 太經典 / 台酒店). */
    reset();
    type_text("w9ru2u0 ");
    check(strcmp(preedit(), "台積電") == 0,
          "toneless ㄊㄞㄐㄧㄉㄧㄢ converts to 台積電");
    if (strcmp(preedit(), "台積電") != 0) {
        fprintf(stderr, "  got preedit=[%s]\n", preedit());
    }
    tap(CHEWING_PLUS_KEY_DOWN, 0, 0);
    check(chewing_plus_candidate_count(s) > 0 &&
              strcmp(chewing_plus_candidate(s, 0), "台積電") == 0,
          "toneless ㄊㄞㄐㄧㄉㄧㄢ first candidate is 台積電");

    /* 2. Toned ㄊㄞˊ ㄐㄧ(Space) ㄉㄧㄢˋ with fuzzy=1 -> 台積電 (not 台酒店).
     */
    reset();
    type_text("w96ru 2u04");
    check(strcmp(preedit(), "台積電") == 0,
          "toned ㄊㄞˊㄐㄧㄉㄧㄢˋ with fuzzy=1 converts to 台積電");

    /* 3. Toned ㄐㄧ(Space) ㄉㄧㄢˋ with fuzzy=1 -> 機電 (not 酒店). */
    reset();
    type_text("ru 2u04");
    check(strcmp(preedit(), "機電") == 0,
          "toned ㄐㄧ ㄉㄧㄢˋ with fuzzy=1 converts to 機電");
    tap(CHEWING_PLUS_KEY_DOWN, 0, 0);
    check(cand_has("機電") && !cand_has("酒店"),
          "toned ㄐㄧ ㄉㄧㄢˋ candidates exclude 酒店");

    /* 4. Toned ㄧ(Space) with fuzzy=1 -> 一 (not 有). */
    reset();
    type_text("u ");
    check(strcmp(preedit(), "一") == 0,
          "toned ㄧ+Space with fuzzy=1 converts to 一");
    tap(CHEWING_PLUS_KEY_DOWN, 0, 0);
    check(cand_has("一") && !cand_has("有") && !cand_has("也"),
          "toned ㄧ+Space candidates exclude non-matching rimes 有/也");

    /* 5. General toneless preedit prefers exact-reading phrases over
     * rime-expanded words across everyday vocabulary (not just modern words).
     */
    reset();
    type_text("ru2u0 ");
    check(strcmp(preedit(), "幾點") == 0 || strcmp(preedit(), "機電") == 0,
          "toneless ㄐㄧㄉㄧㄢ converts to 幾點/機電, not 酒店");
    tap(CHEWING_PLUS_KEY_DOWN, 0, 0);
    check((cand_has("幾點") || cand_has("機電")) && !cand_has("酒店") &&
              !cand_has("經典") && !cand_has("家電"),
          "toneless ㄐㄧㄉㄧㄢ candidates constrain to exact ㄐㄧ+ㄉㄧㄢ");
    if (cand_has("酒店") || cand_has("經典")) {
        dump_cands();
    }

    reset();
    type_text("g2u0 ");
    check(strcmp(preedit(), "十點") == 0 || strcmp(preedit(), "時點") == 0,
          "toneless ㄕㄉㄧㄢ converts to 十點/時點, not 商店");
    reset();
    type_text("vuru ");
    check(strcmp(preedit(), "襲擊") == 0,
          "toneless ㄒㄧㄐㄧ converts to 襲擊, not 小姐");
    reset();
    type_text("rug ");
    check(strcmp(preedit(), "即使") == 0 || strcmp(preedit(), "即時") == 0 ||
              strcmp(preedit(), "及時") == 0,
          "toneless ㄐㄧㄕ converts to 即使/即時, not 就是");
    reset();
    type_text("uru ");
    check(strcmp(preedit(), "以及") == 0 || strcmp(preedit(), "一級") == 0,
          "toneless ㄧㄐㄧ converts to 以及/一級, not 已經");
    reset();
    type_text("ug ");
    check(strcmp(preedit(), "醫師") == 0 || strcmp(preedit(), "意識") == 0 ||
              strcmp(preedit(), "一時") == 0,
          "toneless ㄧㄕ converts to 醫師/意識/一時, not 也是");
    reset();
    type_text("5g ");
    check(strcmp(preedit(), "只是") == 0 || strcmp(preedit(), "知識") == 0,
          "toneless ㄓㄕ converts to 只是/知識, not 這是");
    reset();
    type_text("gru ");
    check(strcmp(preedit(), "實際") == 0 || strcmp(preedit(), "世紀") == 0,
          "toneless ㄕㄐㄧ converts to 實際/世紀, not 時間");
    /* Partial prefix abbreviation still works when no exact phrase exists. */
    reset();
    type_text("ej au 2 cj 2 1 ");
    check(strcmp(preedit(), "國民大會代表") == 0,
          "partial prefix abbreviation ㄍㄨ ㄇㄧ ㄉ ㄏㄨ ㄉ ㄅ still yields "
          "國民大會代表");

    /* 6. Toneless ㄐㄧ single-char candidates filter out 就/將/家/金. */
    reset();
    type_text("rusu3");
    tap(CHEWING_PLUS_KEY_LEFT, 0, 0);
    tap(CHEWING_PLUS_KEY_LEFT, 0, 0);
    tap(CHEWING_PLUS_KEY_DOWN, 0, 0);
    check((cand_has("機") || cand_has("幾") || cand_has("及") ||
           cand_has("記")) &&
              !cand_has("就") && !cand_has("將") && !cand_has("家") &&
              !cand_has("金"),
          "toneless ㄐㄧ candidates exclude non-matching rimes 就/將/家/金");
    if (cand_has("就") || cand_has("將")) {
        dump_cands();
    }

    chewing_plus_free(s);
    session = saved;
}

int main(void) {
    const char *sys = find_sys_path();
    char user_tmpl[] = "/tmp/chewing-plus-abi-XXXXXX";
    char *user;
    chewing_plus_callbacks cb;
    size_t phrase_count = 42;
    char **phrases;

    check(chewing_plus_abi_version() == CHEWING_PLUS_ABI_VERSION,
          "ABI version");
    check(strcmp(chewing_plus_libchewing_pin(), "0.14.0-rc.3") == 0,
          "libchewing pin");
    check(chewing_plus_key(NULL, NULL) == 0, "NULL session is a no-op");

    if (!sys) {
        fprintf(stderr,
                "libchewing 0.14 data not found (set CHEWING_TEST_DATA to the "
                "directory containing static_dict.bin)\n");
        return 1;
    }
    user = mkdtemp(user_tmpl);
    if (!user) {
        perror("mkdtemp");
        return 1;
    }
    session = chewing_plus_new(sys, user);
    if (!session) {
        fprintf(stderr, "chewing_plus_new failed for %s\n", sys);
        return 1;
    }
    check(strcmp(chewing_plus_get_setting(session, "fuzzy"), "1") == 0 &&
              strcmp(chewing_plus_get_setting(session, "live_chars"), "1") == 0,
          "toneless typing and live characters are on by default");
    /* The tests below were written for toned typing; test_fuzzy_and_live
     * turns these back on. */
    chewing_plus_set_setting(session, "fuzzy", "0");
    chewing_plus_set_setting(session, "live_chars", "0");
    memset(&cb, 0, sizeof(cb));
    cb.commit = on_commit;
    chewing_plus_set_callbacks(session, &cb);
    chewing_plus_set_data_paths(session, PLUS_EMOJI_PATH, "", PLUS_ENGLISH_PATH,
                                "");
    chewing_plus_set_calculator(session, 1);
    chewing_plus_set_spacing(session, 1, 1);
    chewing_plus_set_emoji_shortcode(session, 1, ";;", 300);
    chewing_plus_set_english(session, 1, 1, "Control+Shift+Space");
    chewing_plus_set_english_double_tap(session, 1, 300);

    phrases = chewing_plus_user_phrases(session, &phrase_count);
    check(phrases == NULL && phrase_count == 0, "empty user phrase list");
    chewing_plus_free_strings(phrases);

    test_calculator();
    test_spacing();
    test_shortcode();
    test_english();
    test_english_leading_space();
    test_double_shift();
    test_hint_commit();
    test_suggestions();
    test_view();
    test_ascii_mode();
    test_flush_and_page();
    test_settings();
    test_fuzzy_and_live();
    test_fuzzy_user_dict(sys);
    test_sensitive();
    test_adaptive_and_shift_pick(sys);
    test_paste_commits();
    test_bracket_commit();
    test_candidate_highlight();
    test_candidate_adaptive_ranking(sys);
    test_candidate_paging_deep_and_symbol(sys);
    test_exact_syllable_and_modern_phrases(sys);

    /* Voice hotword ranking: explicit user overlay + frecency, filtering out
     * sentence-length or punctuated entries. */
    {
        char dir_tmpl[] = "/tmp/chewing-plus-voice-vocab-XXXXXX";
        char *dir = mkdtemp(dir_tmpl);
        char user_phrases_path[512];
        char usage_path[512];
        char v4[512];
        char csv[512];
        FILE *f;
        chewing_plus_session *vs = NULL;
        char **list = NULL;
        size_t n = 0;
        int found_long = 0, found_punct = 0, found_overlay = 0;
        size_t i;
        if (dir) {
            snprintf(user_phrases_path, sizeof(user_phrases_path),
                     "%s/plus-phrases-user.txt", dir);
            snprintf(usage_path, sizeof(usage_path), "%s/plus-usage.tsv", dir);
            snprintf(v4, sizeof(v4), "%s/v4", dir);
            snprintf(csv, sizeof(csv), "%s/v4/user_dict.csv", dir);
            mkdir(v4, 0700);
            f = fopen(csv, "w");
            if (f) {
                fputs("這是一個超過八個字不該進語音詞表的整句話,ㄓㄜˋ ㄕˋ,0\n",
                      f);
                fputs("含標點，詞,ㄏㄢˊ ㄅㄧㄠ ㄉㄧㄢˇ,0\n", f);
                fputs("冷門專詞,ㄌㄥˇ ㄇㄣˊ ㄓㄨㄢ ㄘˊ,0\n", f);
                fclose(f);
            }
            f = fopen(user_phrases_path, "w");
            if (f) {
                fputs("小麥注音\tㄒㄧㄠˇ ㄇㄞˋ ㄓㄨˋ ㄧㄣ\n", f);
                fclose(f);
            }
            vs = chewing_plus_new(sys, dir);
            check(vs != NULL, "voice vocab session");
            if (vs) {
                chewing_plus_set_phrases_path(vs, PLUS_PHRASES_PATH);
                chewing_plus_set_user_phrases_path(vs, user_phrases_path);
                chewing_plus_set_usage_path(vs, usage_path);
                list = chewing_plus_user_phrases(vs, &n);
                for (i = 0; i < n; i++) {
                    if (strstr(list[i], "超過八個字")) {
                        found_long = 1;
                    }
                    if (strstr(list[i], "，")) {
                        found_punct = 1;
                    }
                    if (strcmp(list[i], "小麥注音") == 0) {
                        found_overlay = 1;
                    }
                }
                check(n == 2, "voice vocab filters sentence and punctuation");
                check(!found_long && !found_punct,
                      "voice vocab drops long sentences and punctuated terms");
                check(found_overlay && n >= 1 &&
                          strcmp(list[0], "小麥注音") == 0,
                      "voice vocab prioritizes explicit user phrase overlay");
                chewing_plus_free_strings(list);
                chewing_plus_free(vs);
            }
        }
    }

    chewing_plus_free(session);
    printf(failures ? "ABI TESTS FAILED (%d)\n" : "ABI TESTS OK\n", failures);
    return failures ? 1 : 0;
}

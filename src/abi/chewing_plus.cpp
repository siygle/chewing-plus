/*
 * SPDX-FileCopyrightText: 2026 siygle
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#include "chewing_plus.h"

#include <chewing.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include "ChewingPlus.h"
#include "PlusData.h"
#include "PlusFeatures.h"
#include "PlusPhrases.h"
#include "PlusUserHistory.h"

namespace {

constexpr int kMaxChiSymbolLen = 18;

// Two-lane 64-bit FNV-1a hash (128-bit digest) for zero-allocation view diff.
struct ViewHash {
    uint64_t lo = 14695981039346656037ULL;
    uint64_t hi = 1099511628211ULL ^ 0x9e3779b97f4a7c15ULL;

    void feedByte(unsigned char b) {
        lo ^= b;
        lo *= 1099511628211ULL;
        hi ^= static_cast<uint64_t>(b) + 0x517cc1b727220a95ULL;
        hi *= 0x100000001b3ULL;
    }
    void feedStr(std::string_view s) {
        for (char c : s) {
            feedByte(static_cast<unsigned char>(c));
        }
        feedByte(0x1f);
    }
    void feedU64(uint64_t v) {
        for (int i = 0; i < 8; ++i) {
            feedByte(static_cast<unsigned char>((v >> (i * 8)) & 0xff));
        }
        feedByte(0x1f);
    }
};

bool IsHanCodePoint(uint32_t cp) {
    return (cp >= 0x4E00 && cp <= 0x9FFF) || (cp >= 0x3400 && cp <= 0x4DBF) ||
           (cp >= 0xF900 && cp <= 0xFAFF) || (cp >= 0x20000 && cp <= 0x2EBEF);
}

struct Utf8Char {
    size_t offset = 0;
    size_t len = 0;
    uint32_t cp = 0;
};

Utf8Char NextUtf8(std::string_view s, size_t i) {
    Utf8Char r{i, 1, 0};
    auto b0 = static_cast<unsigned char>(s[i]);
    if (b0 < 0x80) {
        r.cp = b0;
        return r;
    }
    if ((b0 & 0xE0) == 0xC0 && i + 1 < s.size()) {
        r.len = 2;
        r.cp = ((b0 & 0x1Fu) << 6) |
               (static_cast<unsigned char>(s[i + 1]) & 0x3Fu);
        return r;
    }
    if ((b0 & 0xF0) == 0xE0 && i + 2 < s.size()) {
        r.len = 3;
        r.cp = ((b0 & 0x0Fu) << 12) |
               ((static_cast<unsigned char>(s[i + 1]) & 0x3Fu) << 6) |
               (static_cast<unsigned char>(s[i + 2]) & 0x3Fu);
        return r;
    }
    if ((b0 & 0xF8) == 0xF0 && i + 3 < s.size()) {
        r.len = 4;
        r.cp = ((b0 & 0x07u) << 18) |
               ((static_cast<unsigned char>(s[i + 1]) & 0x3Fu) << 12) |
               ((static_cast<unsigned char>(s[i + 2]) & 0x3Fu) << 6) |
               (static_cast<unsigned char>(s[i + 3]) & 0x3Fu);
        return r;
    }
    return r;
}

std::string ExtractInitials(std::string_view bopomofo) {
    std::string out;
    size_t i = 0;
    while (i < bopomofo.size()) {
        while (i < bopomofo.size() && bopomofo[i] == ' ') {
            ++i;
        }
        if (i >= bopomofo.size()) {
            break;
        }
        size_t end = bopomofo.find(' ', i);
        if (end == std::string_view::npos) {
            end = bopomofo.size();
        }
        if (end - i >= 3) {
            std::string first(bopomofo.substr(i, 3));
            if (chewing_plus::AllBopomofo(first)) {
                out += first;
            }
        }
        i = end;
    }
    return out;
}

size_t CodePoints(const std::string &s) {
    return static_cast<size_t>(
        std::count_if(s.begin(), s.end(),
                      [](unsigned char c) { return (c & 0xC0) != 0x80; }));
}

size_t ByteOffset(const std::string &s, size_t n) {
    size_t i = 0;
    while (i < s.size() && n) {
        ++i;
        while (i < s.size() &&
               (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) {
            ++i;
        }
        --n;
    }
    return i;
}

std::string BufferOf(ChewingContext *ctx) {
    if (!chewing_buffer_Check(ctx)) {
        return {};
    }
    const char *s = chewing_buffer_String_static(ctx);
    return s ? s : "";
}

std::string ZuinOf(ChewingContext *ctx) {
    if (!chewing_bopomofo_Check(ctx)) {
        return {};
    }
    const char *s = chewing_bopomofo_String_static(ctx);
    return s ? s : "";
}

std::string AuxOf(ChewingContext *ctx) {
    if (!chewing_aux_Check(ctx)) {
        return {};
    }
    const char *s = chewing_aux_String_static(ctx);
    return s ? s : "";
}

std::string CommitOf(ChewingContext *ctx) {
    if (!chewing_commit_Check(ctx)) {
        return {};
    }
    const char *s = chewing_commit_String_static(ctx);
    return s ? s : "";
}

struct ModernPhrase {
    const char *phrase;
    const char *bopomofo;
};

constexpr ModernPhrase kModernPhrases[] = {
#define MODERN_PHRASE(p, b) {p, b},
#include "modern_phrases.inc"
#undef MODERN_PHRASE
};

bool IsBuiltinModernPhrase(std::string_view phrase) {
    static const std::unordered_set<std::string_view> kSet = [] {
        std::unordered_set<std::string_view> s;
        s.reserve(sizeof(kModernPhrases) / sizeof(kModernPhrases[0]) * 2);
        for (const auto &m : kModernPhrases) {
            s.insert(m.phrase);
        }
        return s;
    }();
    return kSet.find(phrase) != kSet.end();
}

void SeedModernPhrases(ChewingContext *c) {
    for (const auto &m : kModernPhrases) {
        if (chewing_userphrase_lookup(c, m.phrase, m.bopomofo) == 0) {
            chewing_userphrase_add(c, m.phrase, m.bopomofo);
        }
    }
}

struct DecodedSyllable {
    std::string toneless;
    bool exactOnly = false;
    bool leaksRime = false;
};

// Decode libchewing's 16-bit Syllable encoding:
//   bits 14..9: initial (1..21 -> ㄅ..ㄙ)
//   bits  8..7: medial  (1..3  -> ㄧㄨㄩ)
//   bits  6..3: rime    (1..13 -> ㄚ..ㄦ)
//   bits  2..0: tone    (0 = 1st/none, 1..4 = ˙ˊˇˋ)
DecodedSyllable DecodePhone(uint16_t code) {
    static constexpr const char *kInitials[21] = {
        "ㄅ", "ㄆ", "ㄇ", "ㄈ", "ㄉ", "ㄊ", "ㄋ", "ㄌ", "ㄍ", "ㄎ", "ㄏ",
        "ㄐ", "ㄑ", "ㄒ", "ㄓ", "ㄔ", "ㄕ", "ㄖ", "ㄗ", "ㄘ", "ㄙ",
    };
    static constexpr const char *kMedials[3] = {"ㄧ", "ㄨ", "ㄩ"};
    static constexpr const char *kRimes[13] = {
        "ㄚ", "ㄛ", "ㄜ", "ㄝ", "ㄞ", "ㄟ", "ㄠ",
        "ㄡ", "ㄢ", "ㄣ", "ㄤ", "ㄥ", "ㄦ",
    };
    const unsigned init = (code >> 9) & 0x3Fu;
    const unsigned med = (code >> 7) & 0x03u;
    const unsigned rime = (code >> 3) & 0x0Fu;
    const unsigned tone = code & 0x07u;
    DecodedSyllable out;
    if (init >= 1 && init <= 21) {
        out.toneless += kInitials[init - 1];
    }
    if (med >= 1 && med <= 3) {
        out.toneless += kMedials[med - 1];
    }
    if (rime >= 1 && rime <= 13) {
        out.toneless += kRimes[rime - 1];
    }
    // A syllable with a medial or rime, or a standalone initial (ㄓ..ㄙ), is a
    // complete Mandarin syllable: match its exact toneless reading rather than
    // allowing libchewing's FuzzyPartialPrefix to expand into other rimes
    // (e.g. ㄐㄧ must not match ㄐㄧㄡˇ 酒 or ㄐㄧㄥ 經).
    out.exactOnly = (med != 0 || rime != 0 || (init >= 15 && init <= 21));
    // libchewing's Syllable::starts_with drops to mask 7 or 9 whenever tone==0
    // and rime==0, leaking non-matching rimes.
    out.leaksRime = out.exactOnly && tone == 0 && rime == 0;
    return out;
}

bool MatchesSyllables(const chewing_plus::PhraseIndex &chars,
                      std::string_view cand,
                      const std::vector<DecodedSyllable> &syls) {
    size_t pos = 0;
    for (const auto &syl : syls) {
        if (pos >= cand.size()) {
            return false;
        }
        const Utf8Char ch = NextUtf8(cand, pos);
        const std::string_view sv(cand.data() + ch.offset, ch.len);
        pos += ch.len;
        if (!syl.toneless.empty() &&
            !chars.hasCharReading(sv, syl.toneless, syl.exactOnly)) {
            return false;
        }
    }
    return pos == cand.size();
}

bool IsIncompleteInitial(std::string_view zuin) {
    // ㄅ..ㄒ (U+3105..U+3112: E3 84 85..92) cannot stand alone as a complete
    // Mandarin syllable without a medial or rime.
    return zuin.size() == 3 && static_cast<unsigned char>(zuin[0]) == 0xE3 &&
           static_cast<unsigned char>(zuin[1]) == 0x84 &&
           static_cast<unsigned char>(zuin[2]) >= 0x85 &&
           static_cast<unsigned char>(zuin[2]) <= 0x92;
}

struct Candidate {
    std::string text;
    std::string label;
    int kind = CHEWING_PLUS_CAND_CHEWING;
    int index = 0;
};

struct Session {
    struct Delete {
        void operator()(ChewingContext *ctx) const {
            if (ctx) {
                chewing_delete(ctx);
            }
        }
    };

    std::unique_ptr<ChewingContext, Delete> ctx;
    chewing_plus::ChewingPlus plus;
    chewing_plus::DoubleTap englishTap;
    chewing_plus::Options opt;
    bool sensitive = false;
    bool englishDoubleTap = false;
    bool englishCombo = true;
    bool shiftToggle = false;
    bool asciiMode = false;
    // Lone Left Shift: pressed with nothing else since.
    bool shiftPending = false;
    int64_t shiftDownMs = 0;
    bool easySymbol = false;
    std::string layout = "KB_DEFAULT";
    std::string selKeys = "1234567890";
    std::string emojiBuiltin;
    std::string emojiUser;
    std::string englishBuiltin;
    std::string englishUser;
    std::string phrasesPath;
    std::string userPhrasesPath;
    std::string usagePath;
    bool suggestions = false;
    bool adaptiveSuggestions = true;
    // Initials typed before suggesting phrases (ㄇㄇ -> 媽媽 at 2).
    size_t initialsMin = 2;
    // Likely characters for the syllable being typed (live_chars).
    bool liveChars = false;
    // Toneless typing setting (fuzzy): libchewing stays in Standard mode while
    // every syllable in the current buffer has an explicit tone (so 1st-tone
    // Space like ㄐㄧ/ㄧ/ㄓ never fuzzy-expands into ㄐㄧㄡˇ/ㄧㄡˇ/ㄓㄨㄥ),
    // and switches to Fuzzy only once a toneless syllable enters the buffer.
    bool fuzzyEnabled = false;
    bool bufferHasToneless = false;
    bool engineIsFuzzy = false;
    // Commit the composition as soon as it ends in an opening bracket
    // (bracket_commit), so the application has 「 before anything is pasted.
    bool bracketCommit = true;
    std::string charsPath;
    std::shared_ptr<const chewing_plus::PhraseIndex> chars =
        std::make_shared<chewing_plus::PhraseIndex>();
    // The list holds characters for the reading, not phrases.
    bool suggChars = false;
    std::shared_ptr<const chewing_plus::PhraseIndex> phrases =
        std::make_shared<chewing_plus::PhraseIndex>();
    std::shared_ptr<const chewing_plus::PhraseIndex> userPhrases =
        std::make_shared<chewing_plus::PhraseIndex>();
    std::shared_ptr<chewing_plus::UserHistory> usage =
        std::make_shared<chewing_plus::UserHistory>();
    bool suppressCommitLearn = false;
    bool symbolMenu = false;
    // Current suggestions and what they replace: the last `replaceChars`
    // code points before the cursor in the buffer, or the whole reading.
    std::vector<std::string> sugg;
    size_t replaceChars = 0;
    bool replaceReading = false;
    chewing_plus_callbacks cb{};
    chewing_plus_preceding_text_fn precedingFn = nullptr;
    void *precedingUser = nullptr;

    ~Session() {
        if (usage) {
            usage->saveIfDirty(chewing_plus::UserHistory::nowSeconds(), true);
        }
    }

    // Application text before the cursor, "" when unknown or sensitive.
    std::string applicationPrecedingText() {
        if (sensitive || !precedingFn) {
            return {};
        }
        char buf[64];
        buf[0] = '\0';
        int n = precedingFn(precedingUser, buf, sizeof(buf));
        if (n <= 0) {
            return {};
        }
        buf[sizeof(buf) - 1] = '\0';
        return buf;
    }

    std::string preedit;
    size_t cursor = 0;
    size_t hlStart = 0;
    size_t hlLen = 0;
    std::string aux;
    std::string panelInput;
    int panelKind = CHEWING_PLUS_PANEL_NONE;
    std::vector<Candidate> cands;
    // Cached full candidate list for the current libchewing Selecting state.
    // Built with a single chewing_cand_Enumerate() pass (while libchewing sits
    // at page 0) so page up/down slices in memory without calling libchewing's
    // expensive all_candidates() / decoder.rank() on every turn.
    struct CandCache {
        struct Item {
            std::string text;
            int origIndex = 0;
        };
        bool valid = false;
        int pageSize = 10;
        int currentPage = 0;
        std::vector<Item> items;

        void clear() {
            valid = false;
            currentPage = 0;
            items.clear();
        }
        int totalPages() const {
            if (items.empty() || pageSize <= 0) {
                return 0;
            }
            return (static_cast<int>(items.size()) + pageSize - 1) / pageSize;
        }
    };
    CandCache candCache;
    std::string pendingCommit;
    std::string takenCommit;
    // Current value of every setting, by key (settings.inc).
    std::map<std::string, std::string> settings;
    std::string settingOut;
    // Bumped by refresh() when anything a frontend draws changed.
    uint64_t revision = 1;
    uint64_t lastHashLo = 0;
    uint64_t lastHashHi = 0;
    bool hasHash = false;

    ChewingContext *raw() { return ctx.get(); }

    void syncLibchewingUserPhrases() {
        if (!usage || !raw()) {
            return;
        }
        ChewingContext *c = raw();
        if (chewing_userphrase_enumerate(c) != 0) {
            return;
        }
        std::vector<std::pair<std::string, std::string>> imported;
        unsigned int plen = 0;
        unsigned int blen = 0;
        while (chewing_userphrase_has_next(c, &plen, &blen) &&
               imported.size() < 4000) {
            std::string phrase(plen, '\0');
            std::string bopomofo(blen, '\0');
            if (chewing_userphrase_get(c, phrase.data(), plen, bopomofo.data(),
                                       blen) != 0) {
                break;
            }
            phrase.resize(std::strlen(phrase.c_str()));
            bopomofo.resize(std::strlen(bopomofo.c_str()));
            size_t charsCount = CodePoints(phrase);
            if (charsCount < 2 || IsBuiltinModernPhrase(phrase)) {
                continue;
            }
            std::string abbr = ExtractInitials(bopomofo);
            if (CodePoints(abbr) != charsCount ||
                !chewing_plus::AllBopomofo(abbr)) {
                abbr.clear();
            }
            imported.emplace_back(std::move(phrase), std::move(abbr));
        }
        if (!imported.empty()) {
            usage->importUserPhrases(imported);
        }
    }

    void learnFromCommit(const std::string &text) {
        if (sensitive || !adaptiveSuggestions || suppressCommitLearn ||
            !usage || text.empty()) {
            return;
        }
        const int64_t nowSec = chewing_plus::UserHistory::nowSeconds();
        // Walk contiguous Han runs and apply forward maximum matching (2..6
        // chars) against known phrases, plus single-character frequency.
        std::vector<Utf8Char> run;
        auto flushRun = [&]() {
            const size_t n = run.size();
            if (n == 0 || n > 64) {
                run.clear();
                return;
            }
            for (const auto &ch : run) {
                usage->record(chewing_plus::UserHistory::Kind::Char,
                              std::string_view(text).substr(ch.offset, ch.len),
                              "", 1.0, nowSec);
            }
            size_t pos = 0;
            while (pos + 1 < n) {
                bool matched = false;
                const size_t maxLen = std::min<size_t>(6, n - pos);
                for (size_t len = maxLen; len >= 2; --len) {
                    size_t start = run[pos].offset;
                    size_t end =
                        run[pos + len - 1].offset + run[pos + len - 1].len;
                    std::string_view sub(text.data() + start, end - start);
                    if (phrases->containsText(sub) ||
                        userPhrases->containsText(sub) ||
                        usage->hasPhrase(sub)) {
                        usage->record(chewing_plus::UserHistory::Kind::Phrase,
                                      sub, "", 1.0, nowSec);
                        pos += len;
                        matched = true;
                        break;
                    }
                }
                if (!matched) {
                    ++pos;
                }
            }
            run.clear();
        };

        for (size_t i = 0; i < text.size();) {
            Utf8Char ch = NextUtf8(text, i);
            i += ch.len;
            if (IsHanCodePoint(ch.cp)) {
                run.push_back(ch);
            } else {
                flushRun();
            }
        }
        flushRun();
        usage->saveIfDirty(nowSec, false);
    }

    void commitText(const std::string &text) {
        if (text.empty()) {
            return;
        }
        std::string out = sensitive ? text : plus.postProcessCommit(text);
        learnFromCommit(out);
        pendingCommit += out;
        if (cb.commit) {
            cb.commit(cb.user, out.c_str());
        }
    }

    void reloadData() {
        // Shared with every other session using the same files.
        plus.setShortcodes(opt.emojiShortcode ? chewing_plus::DataCache::emoji(
                                                    emojiBuiltin, emojiUser)
                                              : nullptr);
        plus.setLexicon(opt.english ? chewing_plus::DataCache::english(
                                          englishBuiltin, englishUser)
                                    : nullptr);
    }

    void reloadChars() {
        chars = (!charsPath.empty() && (liveChars || fuzzyEnabled))
                    ? chewing_plus::DataCache::chars(charsPath)
                    : std::make_shared<chewing_plus::PhraseIndex>();
    }

    void setEngineFuzzy(bool on) {
        if (engineIsFuzzy == on) {
            return;
        }
        engineIsFuzzy = on;
        chewing_config_set_int(raw(), "chewing.conversion_engine",
                               on ? FUZZY_CHEWING_CONVERSION_ENGINE
                                  : CHEWING_CONVERSION_ENGINE);
    }

    void clearTonelessIfEmpty() {
        ChewingContext *c = raw();
        if (!chewing_buffer_Check(c) && !chewing_bopomofo_Check(c)) {
            bufferHasToneless = false;
            setEngineFuzzy(false);
        }
    }

    void applyOptions() { plus.setOptions(opt); }

    void applyAdaptiveOptions() {
        ChewingContext *c = raw();
        const bool active = adaptiveSuggestions && !sensitive;
        chewing_set_autoLearn(c,
                              active ? AUTOLEARN_ENABLED : AUTOLEARN_DISABLED);
        chewing_config_set_int(c, "chewing.sort_candidates_by_frequency",
                               active ? 1 : 0);
    }

    void recordManualPick(std::string_view text) {
        if (sensitive || !adaptiveSuggestions || symbolMenu || !usage ||
            text.empty()) {
            return;
        }
        size_t hanCount = 0;
        for (size_t i = 0; i < text.size();) {
            Utf8Char ch = NextUtf8(text, i);
            i += ch.len;
            if (!IsHanCodePoint(ch.cp)) {
                return;
            }
            ++hanCount;
        }
        if (hanCount == 0 || hanCount > 6) {
            return;
        }
        const int64_t nowSec = chewing_plus::UserHistory::nowSeconds();
        usage->record(hanCount == 1 ? chewing_plus::UserHistory::Kind::Char
                                    : chewing_plus::UserHistory::Kind::Phrase,
                      text, "", 2.0, nowSec);
        usage->saveIfDirty(nowSec, false);
    }

    void applyEngine() {
        ChewingContext *c = raw();
        chewing_set_maxChiSymbolLen(c, kMaxChiSymbolLen);
        chewing_set_KBType(c, chewing_KBStr2Num(layout.c_str()));
        chewing_set_ChiEngMode(c, CHINESE_MODE);
        if (selKeys.size() >= 10) {
            int sel[10];
            for (int i = 0; i < 10; i++) {
                sel[i] = static_cast<unsigned char>(selKeys[i]);
            }
            chewing_set_selKey(c, sel, 10);
        }
        chewing_set_escCleanAllBuf(c, 1);
    }

    void refresh() {
        ChewingContext *c = raw();
        const auto &panel = plus.panel();
        cands.clear();
        hlStart = 0;
        hlLen = 0;
        if (panel.active()) {
            preedit = panel.preedit;
            cursor = panel.cursor;
            panelInput = panel.input;
            switch (panel.kind) {
            case chewing_plus::Panel::Kind::Calculator:
                panelKind = CHEWING_PLUS_PANEL_CALCULATOR;
                break;
            case chewing_plus::Panel::Kind::EmojiShortcode:
                panelKind = CHEWING_PLUS_PANEL_EMOJI;
                break;
            case chewing_plus::Panel::Kind::English:
                panelKind = CHEWING_PLUS_PANEL_ENGLISH;
                break;
            case chewing_plus::Panel::Kind::None:
                panelKind = CHEWING_PLUS_PANEL_NONE;
                break;
            }
            const bool english =
                panel.kind == chewing_plus::Panel::Kind::English;
            for (size_t i = 0; i < panel.labels.size() && i < 9; i++) {
                Candidate cand;
                cand.text = panel.labels[i];
                cand.kind = CHEWING_PLUS_CAND_PANEL;
                cand.index = static_cast<int>(i);
                cand.label = std::string(english ? "^" : "⇧") +
                             std::to_string(i + 1) + ". ";
                cands.push_back(std::move(cand));
            }
            aux.clear();
        } else {
            panelKind = CHEWING_PLUS_PANEL_NONE;
            panelInput.clear();
            std::string buffer = BufferOf(c);
            std::string zuin = ZuinOf(c);
            size_t len = CodePoints(buffer);
            int cur = chewing_cursor_Current(c);
            size_t at = buffer.size();
            if (cur >= 0 && static_cast<size_t>(cur) < len) {
                at = ByteOffset(buffer, static_cast<size_t>(cur));
            }
            preedit = buffer.substr(0, at) + zuin + buffer.substr(at);
            cursor = at;
            if (!zuin.empty()) {
                hlStart = at;
                hlLen = zuin.size();
            }
            aux = AuxOf(c);
            if (aux.empty() && !sensitive) {
                aux = plus.englishHint(c);
            }
            fillChewingCandidates(c);
            if (!candCache.valid) {
                symbolMenu = false;
            } else if (zuin.empty() && !symbolMenu && len > 0 && cur >= 0 &&
                       static_cast<size_t>(cur) < len) {
                size_t candLen = 0;
                for (const auto &cand : cands) {
                    if (cand.kind == CHEWING_PLUS_CAND_CHEWING) {
                        candLen = CodePoints(cand.text);
                        break;
                    }
                }
                if (candLen > 0) {
                    const bool backward =
                        chewing_get_phraseChoiceRearward(c) != 0;
                    size_t begin = 0;
                    size_t end = 0;
                    if (backward) {
                        end =
                            std::min<size_t>(static_cast<size_t>(cur) + 1, len);
                        if (candLen <= end) {
                            begin = end - candLen;
                        }
                    } else {
                        begin = static_cast<size_t>(cur);
                        if (begin + candLen <= len) {
                            end = begin + candLen;
                        }
                    }
                    if (end > begin) {
                        hlStart = ByteOffset(buffer, begin);
                        hlLen = ByteOffset(buffer, end) - hlStart;
                    }
                }
            }
        }
        fillSuggestions(c);
        bumpRevision();
        if (cb.updated) {
            cb.updated(cb.user);
        }
    }

    // Zero-allocation digest that changes whenever anything visible changes.
    void bumpRevision() {
        ViewHash h;
        h.feedStr(preedit);
        h.feedU64(cursor);
        h.feedU64(hlStart);
        h.feedU64(hlLen);
        h.feedU64(static_cast<uint64_t>(panelKind));
        h.feedStr(aux);
        h.feedByte(asciiMode ? 'A' : 'C');
        h.feedU64(cands.size());
        for (const auto &c : cands) {
            h.feedStr(c.label);
            h.feedStr(c.text);
        }
        h.feedU64(sugg.size());
        for (const auto &s : sugg) {
            h.feedStr(s);
        }
        if (!hasHash || h.lo != lastHashLo || h.hi != lastHashHi) {
            lastHashLo = h.lo;
            lastHashHi = h.hi;
            hasHash = true;
            ++revision;
        }
    }

    const chewing_plus::UserHistory *activeHistory() const {
        return (!sensitive && adaptiveSuggestions && usage && !usage->empty())
                   ? usage.get()
                   : nullptr;
    }

    // Longest phrase prefix ending at the cursor that has completions, or
    // the reading expanded as initials. Nothing while a candidate list or
    // panel is open, or in a password field.
    void fillSuggestions(ChewingContext *c) {
        sugg.clear();
        replaceChars = 0;
        replaceReading = false;
        suggChars = false;
        if (sensitive || panelKind != CHEWING_PLUS_PANEL_NONE ||
            candCache.valid) {
            return;
        }
        std::string buffer = BufferOf(c);
        std::string zuin = ZuinOf(c);
        const auto *extra = (userPhrases && userPhrases->size() > 0)
                                ? userPhrases.get()
                                : nullptr;
        const auto *hist = activeHistory();
        const int64_t nowSec =
            hist ? chewing_plus::UserHistory::nowSeconds() : 0;
        const bool hasAnyPhrases =
            phrases->size() > 0 || extra != nullptr || hist != nullptr;
        if (!suggestions || !hasAnyPhrases) {
            fillLiveChars(zuin, hist, nowSec);
            return;
        }
        if (!zuin.empty()) {
            // Initials only: each syllable typed as its first symbol, so the
            // reading holds one symbol per key (libchewing overwrites the
            // initial slot, which the frontends see as a growing reading
            // only on layouts that queue them, e.g. Hsu). Use the raw keys
            // recorded for the English hint when the reading does not grow.
            std::string initials = plus.typedInitials(c);
            sugg =
                phrases->expand(initials, 9, initialsMin, extra, hist, nowSec);
            replaceReading = !sugg.empty();
            if (!replaceReading) {
                fillLiveChars(zuin, hist, nowSec);
                return;
            }
            if (replaceReading && initials != zuin) {
                // Show the text before the initials, then all of them.
                // libchewing shows only the last one, and with toneless
                // typing it has turned the others into characters.
                size_t start = plus.initialsStart();
                size_t keep = std::min(start, CodePoints(buffer));
                preedit = buffer.substr(0, ByteOffset(buffer, keep)) + initials;
                hlStart = ByteOffset(buffer, keep);
                hlLen = initials.size();
                cursor = preedit.size();
            }
            return;
        }
        size_t len = CodePoints(buffer);
        int cur = chewing_cursor_Current(c);
        size_t end = (cur >= 0 && static_cast<size_t>(cur) < len)
                         ? static_cast<size_t>(cur)
                         : len;
        // Try the longest tail first (up to 6 characters) so 中華 wins over 華.
        for (size_t n = std::min<size_t>(end, 6); n >= 2; --n) {
            size_t from = ByteOffset(buffer, end - n);
            std::string tail =
                buffer.substr(from, ByteOffset(buffer, end) - from);
            auto found = phrases->complete(tail, 9, 2, extra, hist, nowSec);
            if (!found.empty()) {
                sugg = std::move(found);
                replaceChars = n;
                return;
            }
        }
    }

    // ㄋ -> 你 年 您: characters whose toneless reading starts with what is
    // typed so far. Tones in the reading are dropped before the lookup.
    void fillLiveChars(const std::string &zuin,
                       const chewing_plus::UserHistory *hist, int64_t nowSec) {
        if (!liveChars || zuin.empty() || chars->size() == 0) {
            return;
        }
        std::string reading;
        for (size_t i = 0; i < zuin.size();) {
            auto b = static_cast<unsigned char>(zuin[i]);
            size_t n = b < 0x80 ? 1 : b < 0xE0 ? 2 : b < 0xF0 ? 3 : 4;
            std::string cp = zuin.substr(i, n);
            if (chewing_plus::AllBopomofo(cp)) {
                reading += cp;
            }
            i += n;
        }
        sugg = chars->byReading(reading, 9, nullptr, hist, nowSec);
        replaceReading = !sugg.empty();
        suggChars = replaceReading;
    }

    void selectSuggestion(ChewingContext *c, int index) {
        if (index < 0 || index >= static_cast<int>(sugg.size())) {
            return;
        }
        std::string pick = sugg[index];
        if (!sensitive && adaptiveSuggestions && usage) {
            const int64_t nowSec = chewing_plus::UserHistory::nowSeconds();
            usage->record(suggChars ? chewing_plus::UserHistory::Kind::Char
                                    : chewing_plus::UserHistory::Kind::Phrase,
                          pick, "", 2.0, nowSec);
            usage->saveIfDirty(nowSec, false);
        }
        struct SuppressGuard {
            bool &flag;
            explicit SuppressGuard(bool &f) : flag(f) { flag = true; }
            ~SuppressGuard() { flag = false; }
        } guard(suppressCommitLearn);
        if (suggChars) {
            // A character for the syllable being typed: it replaces the
            // reading. libchewing's buffer cannot hold an arbitrary
            // character, so the composition is committed with it at the
            // cursor (the same path as dictation and emoji).
            insertText(c, pick);
            return;
        }
        if (replaceReading) {
            chewing_plus::ChewingPlus::dropAfter(c, plus.initialsStart());
            plus.reset();
        } else {
            for (size_t i = 0; i < replaceChars; ++i) {
                chewing_handle_Backspace(c);
            }
        }
        insertText(c, pick);
    }

    // Same path as dictation: ASCII stays in the buffer, anything else is
    // committed with the composition around it.
    void insertText(ChewingContext *c, const std::string &text) {
        plus.insertDictation(c, text,
                             [this](const std::string &t) { commitText(t); });
    }

    void populateCandCache(ChewingContext *c) {
        candCache.clear();
        const int pageSize = chewing_cand_ChoicePerPage(c);
        if (pageSize <= 0) {
            return;
        }
        candCache.pageSize = pageSize;
        // Single-pass enumeration from libchewing:
        // - When not in Selecting state, chewing_cand_Enumerate() is a no-op
        //   and chewing_cand_hasNext() returns 0 without calling
        //   all_candidates().
        // - When in Selecting state at page 0 (maintained by virtual paging),
        //   chewing_cand_Enumerate() computes all_candidates() ONCE and yields
        //   every candidate 0..total-1.
        const int libPage = chewing_cand_CurrentPage(c);
        const int baseIndex = libPage > 0 ? libPage * pageSize : 0;
        chewing_cand_Enumerate(c);
        int idx = 0;
        while (chewing_cand_hasNext(c)) {
            const char *s = chewing_cand_String_static(c);
            candCache.items.push_back({s ? s : "", baseIndex + idx});
            ++idx;
        }
        if (candCache.items.empty()) {
            return;
        }
        candCache.valid = true;
        candCache.currentPage = 0;

        // In fuzzy mode, libchewing's FuzzyPartialPrefix expands rime-less
        // syllables (e.g. ㄐㄧ -> ㄐㄧㄡˇ 酒, ㄧ -> ㄧㄡˇ 有, ㄓ -> ㄓㄨㄥ 中).
        // When the user typed complete syllables, constrain the candidate list
        // to entries matching those syllables' exact toneless readings.
        if (engineIsFuzzy && !symbolMenu && chars && chars->size() > 0 &&
            candCache.items.size() > 1) {
            const std::string buffer = BufferOf(c);
            const size_t bufLen = CodePoints(buffer);
            const int cur = chewing_cursor_Current(c);
            const int phoneLen = chewing_get_phoneSeqLen(c);
            const size_t candLen = CodePoints(candCache.items[0].text);
            if (phoneLen > 0 && static_cast<size_t>(phoneLen) == bufLen &&
                candLen > 0 && cur >= 0 && static_cast<size_t>(cur) < bufLen) {
                const bool backward = chewing_get_phraseChoiceRearward(c) != 0;
                size_t begin = 0;
                size_t end = 0;
                if (backward) {
                    end =
                        std::min<size_t>(static_cast<size_t>(cur) + 1, bufLen);
                    if (candLen <= end) {
                        begin = end - candLen;
                    }
                } else {
                    begin = static_cast<size_t>(cur);
                    if (begin + candLen <= bufLen) {
                        end = begin + candLen;
                    }
                }
                if (end > begin && end - begin == candLen) {
                    unsigned short *phones = chewing_get_phoneSeq(c);
                    if (phones) {
                        std::vector<DecodedSyllable> syls;
                        syls.reserve(candLen);
                        bool anyLeak = false;
                        for (size_t k = begin; k < end; ++k) {
                            DecodedSyllable d = DecodePhone(phones[k]);
                            anyLeak |= d.leaksRime;
                            syls.push_back(std::move(d));
                        }
                        chewing_free(phones);
                        if (anyLeak) {
                            std::vector<CandCache::Item> filtered;
                            filtered.reserve(candCache.items.size());
                            for (auto &item : candCache.items) {
                                if (MatchesSyllables(*chars, item.text, syls)) {
                                    filtered.push_back(std::move(item));
                                }
                            }
                            if (!filtered.empty()) {
                                candCache.items = std::move(filtered);
                            }
                        }
                    }
                }
            }
        }

        // Apply adaptive UserHistory frecency boost once across the entire
        // list so paging past index 500 stays intact and O(1).
        const auto *hist = !symbolMenu ? activeHistory() : nullptr;
        if (hist && candCache.items.size() > 1) {
            const int64_t nowSec = chewing_plus::UserHistory::nowSeconds();
            const size_t n = candCache.items.size();
            std::vector<double> scores(n);
            bool anyBoost = false;
            for (size_t i = 0; i < n; ++i) {
                const auto kind = CodePoints(candCache.items[i].text) == 1
                                      ? chewing_plus::UserHistory::Kind::Char
                                      : chewing_plus::UserHistory::Kind::Phrase;
                const double b =
                    hist->boost(kind, candCache.items[i].text, nowSec);
                if (b > 0.0) {
                    anyBoost = true;
                }
                const double base =
                    12.0 - 1.5 * std::log2(1.0 + static_cast<double>(i));
                scores[i] = base + b;
            }
            if (anyBoost) {
                std::vector<size_t> order(n);
                for (size_t i = 0; i < n; ++i) {
                    order[i] = i;
                }
                std::stable_sort(order.begin(), order.end(),
                                 [&scores](size_t a, size_t b) {
                                     return scores[a] > scores[b] + 1e-9;
                                 });
                std::vector<CandCache::Item> sorted;
                sorted.reserve(n);
                for (size_t i : order) {
                    sorted.push_back(std::move(candCache.items[i]));
                }
                candCache.items = std::move(sorted);
            }
        }
    }

    void fillChewingCandidates(ChewingContext *c) {
        if (!candCache.valid) {
            populateCandCache(c);
        } else {
            const int ps = chewing_cand_ChoicePerPage(c);
            if (ps > 0 && ps != candCache.pageSize) {
                candCache.pageSize = ps;
                const int pages = candCache.totalPages();
                if (candCache.currentPage >= pages) {
                    candCache.currentPage = pages > 0 ? pages - 1 : 0;
                }
            }
        }
        if (!candCache.valid || candCache.items.empty()) {
            return;
        }
        const int pageSize = candCache.pageSize;
        const int start = candCache.currentPage * pageSize;
        const int total = static_cast<int>(candCache.items.size());
        const int end = std::min(start + pageSize, total);
        for (int i = start; i < end; ++i) {
            const int slot = i - start;
            Candidate cand;
            cand.text = candCache.items[i].text;
            cand.kind = CHEWING_PLUS_CAND_CHEWING;
            cand.index = candCache.items[i].origIndex;
            if (slot < 10 && slot < static_cast<int>(selKeys.size())) {
                cand.label = std::string(1, selKeys[slot]) + ". ";
            }
            cands.push_back(std::move(cand));
        }
    }

    // Fast path for page switches within the cached candidate list:
    // preedit, cursor, highlight, aux, and suggestions do not change.
    void refreshPageOnly() {
        cands.clear();
        fillChewingCandidates(raw());
        bumpRevision();
        if (cb.updated) {
            cb.updated(cb.user);
        }
    }

    void setAscii(bool on) {
        if (on == asciiMode) {
            return;
        }
        if (on) {
            flush(CHEWING_PLUS_FLUSH_DEFAULT);
        }
        asciiMode = on;
        shiftPending = false;
        refresh();
    }

    // Commit as asked, then leave everything empty.
    void flush(int mode) {
        ChewingContext *c = raw();
        std::string text;
        if (plus.panel().active()) {
            // A Plus panel holds typed input, not a composition.
            if (mode == CHEWING_PLUS_FLUSH_PREEDIT) {
                text = BufferOf(c);
            }
        } else if (mode != CHEWING_PLUS_FLUSH_CLEAR) {
            chewing_cand_close(c);
            if (chewing_buffer_Check(c) && chewing_commit_preedit_buf(c) == 0) {
                text = CommitOf(c);
            }
            if (mode == CHEWING_PLUS_FLUSH_PREEDIT) {
                text += BufferOf(c) + ZuinOf(c);
            }
        }
        plus.reset();
        englishTap.reset();
        symbolMenu = false;
        candCache.clear();
        bufferHasToneless = false;
        setEngineFuzzy(false);
        chewing_cand_close(c);
        chewing_clean_preedit_buf(c);
        chewing_clean_bopomofo_buf(c);
        chewing_Reset(c);
        if (!text.empty()) {
            commitText(text);
        }
        if (usage) {
            usage->saveIfDirty(chewing_plus::UserHistory::nowSeconds(), true);
        }
        refresh();
    }

    // Switch to the next phrase length (or wrap back to the longest), just
    // like libchewing's PhraseSelector::next(). Returns false when there is
    // only one selection point (e.g. a single character or symbol menu).
    bool rotateSelectionPoint(ChewingContext *c) {
        if (chewing_cand_list_has_next(c) == 1) {
            chewing_cand_list_next(c);
            candCache.clear();
            refresh();
            return true;
        }
        if (chewing_cand_list_has_prev(c) == 1) {
            chewing_cand_list_first(c);
            candCache.clear();
            refresh();
            return true;
        }
        return false;
    }

    // Wrap from the last page to the first and back, like fcitx5-chewing.
    bool page(bool next) {
        ChewingContext *c = raw();
        if (!candCache.valid || candCache.items.empty()) {
            return false;
        }
        const int pages = candCache.totalPages();
        if (pages <= 0) {
            return false;
        }
        if (next) {
            if (candCache.currentPage + 1 < pages) {
                ++candCache.currentPage;
                refreshPageOnly();
                return true;
            }
            if (rotateSelectionPoint(c)) {
                return true;
            }
            candCache.currentPage = 0;
            refreshPageOnly();
            return true;
        }
        if (candCache.currentPage > 0) {
            --candCache.currentPage;
            refreshPageOnly();
            return true;
        }
        if (rotateSelectionPoint(c)) {
            return true;
        }
        candCache.currentPage = pages - 1;
        refreshPageOnly();
        return true;
    }

    bool toggleEnglish() {
        if (sensitive) {
            return false;
        }
        return plus.toggleEnglish(
            raw(), [this](const std::string &t) { commitText(t); });
    }

    void selectChewing(ChewingContext *c, int globalIndex,
                       const std::string &candText) {
        if (globalIndex < 0) {
            return;
        }
        // Virtual paging keeps libchewing at page 0, so
        // chewing_cand_choose_by_index(c, globalIndex) selects directly in a
        // single call without paging Left/Right through libchewing.
        const int libPage = chewing_cand_CurrentPage(c);
        const int pageSize = chewing_get_candPerPage(c);
        int offset = globalIndex - libPage * pageSize;
        if (libPage > 0 && offset < 0) {
            int targetPage = pageSize > 0 ? globalIndex / pageSize : 0;
            int lastPage = libPage;
            while (targetPage < chewing_cand_CurrentPage(c)) {
                chewing_handle_Left(c);
                if (lastPage == chewing_cand_CurrentPage(c)) {
                    break;
                }
                lastPage = chewing_cand_CurrentPage(c);
            }
            offset = globalIndex - chewing_cand_CurrentPage(c) * pageSize;
        }
        candCache.clear();
        if (offset < 0 || chewing_cand_choose_by_index(c, offset) != 0) {
            return;
        }
        recordManualPick(candText);
        if (auto text = CommitOf(c); !text.empty()) {
            commitText(text);
        }
    }

    int handle(const chewing_plus_key_event &ev) {
        ChewingContext *c = raw();
        const bool release = (ev.mods & CHEWING_PLUS_MOD_RELEASE) != 0;
        const bool ctrl = (ev.mods & CHEWING_PLUS_MOD_CTRL) != 0;
        const bool shift = (ev.mods & CHEWING_PLUS_MOD_SHIFT) != 0;
        const bool alt = (ev.mods & CHEWING_PLUS_MOD_ALT) != 0;
        const int64_t now =
            ev.time_ms >= 0
                ? ev.time_ms
                : std::chrono::duration_cast<std::chrono::milliseconds>(
                      std::chrono::steady_clock::now().time_since_epoch())
                      .count();
        plus.setNowMs(now);

        if (shiftToggle && !sensitive) {
            if (ev.key == CHEWING_PLUS_KEY_SHIFT_L) {
                if (!release) {
                    shiftPending = true;
                    shiftDownMs = now;
                } else if (shiftPending && now - shiftDownMs <= 500) {
                    shiftPending = false;
                    setAscii(!asciiMode);
                    return 1;
                }
            } else {
                shiftPending = false;
            }
        }
        if (asciiMode) {
            return 0;
        }

        if (opt.english && englishDoubleTap) {
            const bool watched = ev.key == CHEWING_PLUS_KEY_SHIFT_R;
            if (englishTap.onKey(watched, release, now) && !sensitive &&
                toggleEnglish()) {
                candCache.clear();
                refresh();
                return 1;
            }
        }
        if (release) {
            return 0;
        }

        // Paste (Ctrl+V, Ctrl+Shift+V, Shift+Insert) while composing: commit
        // the composition first, so the pasted text lands after it (type
        // 「, paste, then 」). The key itself still goes to the application.
        const bool isPaste =
            !alt && ((ctrl && (ev.ascii == 'v' || ev.ascii == 'V')) ||
                     (shift && !ctrl && ev.key == CHEWING_PLUS_KEY_INSERT));
        if (isPaste) {
            if (plus.panel().active()) {
                plus.reset(); // A Plus panel's typed input is dropped.
            }
            if (chewing_buffer_Check(c) || chewing_bopomofo_Check(c)) {
                flush(CHEWING_PLUS_FLUSH_DEFAULT);
            } else {
                refresh();
            }
            return 0;
        }

        const bool isBackspace = ev.key == CHEWING_PLUS_KEY_BACKSPACE;
        const bool isEscape = ev.key == CHEWING_PLUS_KEY_ESCAPE;
        const bool isReturn = ev.key == CHEWING_PLUS_KEY_RETURN;
        const bool isSpace =
            ev.key == CHEWING_PLUS_KEY_SPACE || ev.ascii == ' ';
        const uint32_t ascii = ev.ascii;

        if (!sensitive) {
            if (opt.english && englishCombo && isSpace && ctrl && shift &&
                !alt && toggleEnglish()) {
                candCache.clear();
                refresh();
                return 1;
            }
            if (plus.panel().active()) {
                const bool english =
                    plus.panel().kind == chewing_plus::Panel::Kind::English;
                const bool selMod = english ? ctrl : shift;
                int digit = -1;
                if (ev.keycode >= 10 && ev.keycode <= 18) {
                    digit = ev.keycode - 10;
                } else if (ascii >= '1' && ascii <= '9') {
                    digit = static_cast<int>(ascii - '1');
                }
                if (selMod && digit >= 0) {
                    plus.select(c, digit, [this](const std::string &t) {
                        commitText(t);
                    });
                    refresh();
                    return 1;
                }
            } else if (cands.empty() && !sugg.empty() && shift && !ctrl &&
                       !alt) {
                // Shift+1..9 selects a phrase or live-character suggestion
                // while no candidate list or Plus panel is open.
                int digit = -1;
                if (ev.keycode >= 10 && ev.keycode <= 18) {
                    digit = ev.keycode - 10;
                } else if (ev.keycode == 0 && ascii >= '1' && ascii <= '9') {
                    digit = static_cast<int>(ascii - '1');
                }
                if (digit >= 0 && digit < static_cast<int>(sugg.size())) {
                    selectSuggestion(c, digit);
                    candCache.clear();
                    refresh();
                    return 1;
                }
            }
            char plusAscii = 0;
            if (!ctrl && ascii >= 0x20 && ascii < 0x7f) {
                plusAscii = static_cast<char>(ascii);
            }
            auto handled = plus.onKey(
                c, ctrl ? 0 : plusAscii, ctrl, isBackspace, isEscape, isReturn,
                isSpace, [this](const std::string &t) { commitText(t); });
            if (handled == chewing_plus::Handled::Yes) {
                candCache.clear();
                refresh();
                return 1;
            }
        }

        if (plus.panel().active()) {
            refresh();
            return 1;
        }

        const char trackAscii = (!ctrl && ascii > 0x20 && ascii < 0x7f)
                                    ? static_cast<char>(ascii)
                                    : 0;
        if (layout == "KB_HANYU_PINYIN" && trackAscii &&
            ZuinOf(c).size() >= 9) {
            refresh();
            return 1;
        }

        const bool hadCandidates = candCache.valid && !candCache.items.empty();
        if (hadCandidates) {
            if (ascii >= 0x20 && ascii < 0x7f && !ctrl &&
                ev.key == CHEWING_PLUS_KEY_NONE) {
                auto pos = selKeys.find(static_cast<char>(ascii));
                if (pos != std::string::npos) {
                    int slot = 0;
                    for (const auto &cand : cands) {
                        if (cand.kind != CHEWING_PLUS_CAND_CHEWING) {
                            continue;
                        }
                        if (slot == static_cast<int>(pos)) {
                            const Candidate chosen = cand;
                            selectChewing(c, chosen.index, chosen.text);
                            commitAtOpeningBracket();
                            refresh();
                            return 1;
                        }
                        ++slot;
                    }
                    // Out-of-range selection key on a short last page: absorb
                    // without letting libchewing pick from its page 0.
                    return 1;
                }
            }
            if (!shift && !ctrl && !alt) {
                const int pages = candCache.totalPages();
                if (ev.key == CHEWING_PLUS_KEY_PAGE_DOWN ||
                    ev.key == CHEWING_PLUS_KEY_RIGHT) {
                    candCache.currentPage = (candCache.currentPage + 1 < pages)
                                                ? (candCache.currentPage + 1)
                                                : 0;
                    refreshPageOnly();
                    return 1;
                }
                if (ev.key == CHEWING_PLUS_KEY_PAGE_UP ||
                    ev.key == CHEWING_PLUS_KEY_LEFT) {
                    candCache.currentPage = (candCache.currentPage > 0)
                                                ? (candCache.currentPage - 1)
                                                : (pages - 1);
                    refreshPageOnly();
                    return 1;
                }
                if (ev.key == CHEWING_PLUS_KEY_DOWN || isSpace) {
                    if (candCache.currentPage + 1 < pages) {
                        ++candCache.currentPage;
                        refreshPageOnly();
                        return 1;
                    }
                    if (rotateSelectionPoint(c)) {
                        return 1;
                    }
                    candCache.currentPage = 0;
                    refreshPageOnly();
                    return 1;
                }
            }
        }
        bool dispatched = true;
        if (isSpace && shift && !ctrl) {
            chewing_handle_ShiftSpace(c);
        } else if (isSpace) {
            if (fuzzyEnabled && !bufferHasToneless && !hadCandidates &&
                IsIncompleteInitial(ZuinOf(c))) {
                // Incomplete initial + Space (e.g. ㄍ<Space>, ㄉ<Space>):
                // Standard clears invalid readings, so switch to Fuzzy first.
                setEngineFuzzy(true);
                bufferHasToneless = true;
            }
            chewing_handle_Space(c);
        } else if (ev.key == CHEWING_PLUS_KEY_TAB) {
            chewing_handle_Tab(c);
        } else if (ascii >= 0x20 && ascii < 0x7f && !ctrl &&
                   ev.key == CHEWING_PLUS_KEY_NONE) {
            if (shift && easySymbol) {
                chewing_set_easySymbolInput(c, 1);
            }
            const bool isDefaultToneKey =
                layout == "KB_DEFAULT" &&
                (ascii == '3' || ascii == '4' || ascii == '6' || ascii == '7');
            const bool probeFuzzy = fuzzyEnabled && !bufferHasToneless &&
                                    !hadCandidates && !isDefaultToneKey &&
                                    !ZuinOf(c).empty();
            size_t prevBufLen = 0;
            if (probeFuzzy) {
                prevBufLen = CodePoints(BufferOf(c));
                setEngineFuzzy(true);
            }
            chewing_handle_Default(c, static_cast<int>(ascii));
            if (probeFuzzy) {
                if (CodePoints(BufferOf(c)) > prevBufLen &&
                    !ZuinOf(c).empty()) {
                    bufferHasToneless = true;
                } else {
                    setEngineFuzzy(false);
                }
            }
            chewing_set_easySymbolInput(c, 0);
        } else if (isBackspace) {
            if (!chewing_buffer_Check(c) && !chewing_bopomofo_Check(c)) {
                return 0;
            }
            chewing_handle_Backspace(c);
            if (!chewing_buffer_Check(c) && !chewing_bopomofo_Check(c)) {
                plus.reset();
                symbolMenu = false;
                candCache.clear();
                bufferHasToneless = false;
                setEngineFuzzy(false);
                chewing_cand_close(c);
                chewing_clean_preedit_buf(c);
                chewing_clean_bopomofo_buf(c);
                chewing_Reset(c);
                refresh();
                return 1;
            }
        } else if (isEscape) {
            chewing_handle_Esc(c);
        } else if (ev.key == CHEWING_PLUS_KEY_DELETE) {
            if (!chewing_buffer_Check(c) && !chewing_bopomofo_Check(c)) {
                return 0;
            }
            chewing_handle_Del(c);
            if (!chewing_buffer_Check(c) && !chewing_bopomofo_Check(c)) {
                plus.reset();
                symbolMenu = false;
                candCache.clear();
                bufferHasToneless = false;
                setEngineFuzzy(false);
                chewing_cand_close(c);
                chewing_clean_preedit_buf(c);
                chewing_clean_bopomofo_buf(c);
                chewing_Reset(c);
                refresh();
                return 1;
            }
        } else if (ev.key == CHEWING_PLUS_KEY_UP) {
            chewing_handle_Up(c);
        } else if (ev.key == CHEWING_PLUS_KEY_DOWN) {
            chewing_handle_Down(c);
        } else if (ev.key == CHEWING_PLUS_KEY_PAGE_DOWN) {
            chewing_handle_PageDown(c);
        } else if (ev.key == CHEWING_PLUS_KEY_PAGE_UP) {
            chewing_handle_PageUp(c);
        } else if (ev.key == CHEWING_PLUS_KEY_RIGHT && shift) {
            chewing_handle_ShiftRight(c);
        } else if (ev.key == CHEWING_PLUS_KEY_LEFT && shift) {
            chewing_handle_ShiftLeft(c);
        } else if (ev.key == CHEWING_PLUS_KEY_RIGHT) {
            chewing_handle_Right(c);
        } else if (ev.key == CHEWING_PLUS_KEY_LEFT) {
            chewing_handle_Left(c);
        } else if (ev.key == CHEWING_PLUS_KEY_HOME) {
            chewing_handle_Home(c);
        } else if (ev.key == CHEWING_PLUS_KEY_END) {
            chewing_handle_End(c);
        } else if (isReturn) {
            chewing_handle_Enter(c);
        } else if (ctrl && ascii >= '0' && ascii <= '9') {
            chewing_handle_CtrlNum(c, static_cast<int>(ascii));
            if (ascii >= '2' && ascii <= '9' && !sensitive &&
                adaptiveSuggestions) {
                syncLibchewingUserPhrases();
            }
        } else {
            dispatched = false;
        }

        if (!dispatched) {
            return 0;
        }
        if (chewing_keystroke_CheckIgnore(c)) {
            return 0;
        }
        if (!hadCandidates && ascii == '`' && !ctrl &&
            ev.key == CHEWING_PLUS_KEY_NONE) {
            // Tentatively mark symbol menu; refresh() clears it if no
            // candidate list actually opened.
            symbolMenu = true;
        }
        int absorb = chewing_keystroke_CheckAbsorb(c);
        if (auto text = CommitOf(c); !text.empty()) {
            commitText(text);
            absorb = 1;
        }
        plus.afterChewingKey(c, trackAscii, isBackspace);
        if (commitAtOpeningBracket()) {
            absorb = 1;
        }
        clearTonelessIfEmpty();
        if (!hadCandidates || absorb) {
            candCache.clear();
        }
        refresh();
        return absorb ? 1 : 0;
    }

    // The composition ends in an opening bracket (typed, or picked from the
    // symbol list) with nothing after it: commit it now, so the application
    // holds 「 and whatever comes next, pasted or typed, lands after it.
    bool commitAtOpeningBracket() {
        if (!bracketCommit || sensitive || plus.panel().active()) {
            return false;
        }
        ChewingContext *c = raw();
        if (chewing_bopomofo_Check(c)) {
            return false;
        }
        const std::string buffer = BufferOf(c);
        if (buffer.empty() || !chewing_plus::EndsWithOpeningBracket(buffer)) {
            return false;
        }
        const int cursor = chewing_cursor_Current(c);
        if (cursor < 0 || static_cast<size_t>(cursor) != CodePoints(buffer)) {
            return false; // Typed in the middle: keep editing.
        }
        if (chewing_cand_TotalChoice(c) > 0) {
            return false;
        }
        flush(CHEWING_PLUS_FLUSH_DEFAULT);
        return true;
    }
};

Session *S(chewing_plus_session *session) {
    return reinterpret_cast<Session *>(session);
}
const Session *S(const chewing_plus_session *session) {
    return reinterpret_cast<const Session *>(session);
}

} // namespace

namespace {

struct SettingRow {
    const char *key;
    int type;
    const char *defaultValue;
    const char *labelEn;
    const char *labelZh;
};

constexpr SettingRow kSettings[] = {
#define BOOL CHEWING_PLUS_SETTING_BOOL
#define INT CHEWING_PLUS_SETTING_INT
#define STRING CHEWING_PLUS_SETTING_STRING
#define SETTING(key, type, def, en, zh) {#key, type, def, en, zh},
#include "settings.inc"
#undef SETTING
#undef BOOL
#undef INT
#undef STRING
};

const SettingRow *FindSetting(const char *key) {
    if (!key) {
        return nullptr;
    }
    for (const auto &row : kSettings) {
        if (std::strcmp(row.key, key) == 0) {
            return &row;
        }
    }
    return nullptr;
}

// "1"/"0" for a boolean, or "" if it does not parse.
std::string ParseBool(const char *value) {
    std::string v = value ? value : "";
    std::transform(v.begin(), v.end(), v.begin(),
                   [](unsigned char c) { return std::tolower(c); });
    if (v == "1" || v == "true" || v == "on" || v == "yes") {
        return "1";
    }
    if (v == "0" || v == "false" || v == "off" || v == "no") {
        return "0";
    }
    return "";
}

bool ParseInt(const char *value, int &out) {
    if (!value || !*value) {
        return false;
    }
    char *end = nullptr;
    long n = std::strtol(value, &end, 10);
    if (*end != '\0' || n < -100000 || n > 100000) {
        return false;
    }
    out = static_cast<int>(n);
    return true;
}

// Push the stored values into the engine. Grouped settings (spacing,
// shortcode, English) are applied together from their stored keys.
void ApplySetting(chewing_plus_session *session, const std::string &key) {
    auto &st = S(session)->settings;
    auto on = [&st](const char *k) { return st[k] == "1" ? 1 : 0; };
    auto num = [&st](const char *k) {
        int n = 0;
        ParseInt(st[k].c_str(), n);
        return n;
    };
    if (key == "calculator") {
        chewing_plus_set_calculator(session, on("calculator"));
    } else if (key == "space_letters" || key == "space_digits") {
        chewing_plus_set_spacing(session, on("space_letters"),
                                 on("space_digits"));
    } else if (key == "shortcode" || key == "shortcode_prefix" ||
               key == "shortcode_tap_ms") {
        chewing_plus_set_emoji_shortcode(session, on("shortcode"),
                                         st["shortcode_prefix"].c_str(),
                                         num("shortcode_tap_ms"));
    } else if (key == "english" || key == "english_hint") {
        chewing_plus_set_english(session, on("english"), on("english_hint"),
                                 nullptr);
    } else if (key == "english_hint_commit") {
        chewing_plus_set_english_hint_commit(session,
                                             on("english_hint_commit"));
    } else if (key == "suggestions") {
        chewing_plus_set_suggestions(session, on("suggestions"), nullptr);
    } else if (key == "adaptive_suggestions") {
        auto *s = S(session);
        s->adaptiveSuggestions = on("adaptive_suggestions") != 0;
        s->applyAdaptiveOptions();
        if (s->adaptiveSuggestions) {
            s->syncLibchewingUserPhrases();
        }
        s->candCache.clear();
        s->refresh();
    } else if (key == "fuzzy") {
        auto *s = S(session);
        s->fuzzyEnabled = on("fuzzy") != 0;
        if (!s->fuzzyEnabled) {
            s->bufferHasToneless = false;
        }
        s->setEngineFuzzy(s->fuzzyEnabled && s->bufferHasToneless);
        s->reloadChars();
        s->candCache.clear();
        s->refresh();
    } else if (key == "live_chars") {
        auto *s = S(session);
        s->liveChars = on("live_chars");
        s->reloadChars();
        s->refresh();
    } else if (key == "initials_min") {
        // Below 2 every lone initial would list thousands of phrases.
        S(session)->initialsMin =
            static_cast<size_t>(std::max(2, num("initials_min")));
        S(session)->refresh();
    } else if (key == "bracket_commit") {
        S(session)->bracketCommit = on("bracket_commit") != 0;
    } else if (key == "shift_toggle") {
        chewing_plus_set_shift_toggle(session, on("shift_toggle"));
    } else if (key == "easy_symbol") {
        chewing_plus_set_easy_symbol(session, on("easy_symbol"));
    } else if (key == "keyboard_layout") {
        chewing_plus_set_keyboard_layout(session,
                                         st["keyboard_layout"].c_str());
    } else if (key == "selection_keys") {
        chewing_plus_set_selection_keys(session, st["selection_keys"].c_str());
    } else if (key == "page_size") {
        chewing_plus_set_page_size(session, num("page_size"));
    } else if (key == "space_as_selection") {
        chewing_plus_set_space_as_selection(session, on("space_as_selection"));
    } else if (key == "add_phrase_forward" || key == "choice_backward" ||
               key == "auto_shift_cursor") {
        chewing_plus_set_phrase_options(session, on("add_phrase_forward"),
                                        on("choice_backward"),
                                        on("auto_shift_cursor"));
    }
}

bool IsVoiceHotword(std::string_view phrase) {
    size_t cps = 0;
    size_t i = 0;
    while (i < phrase.size()) {
        Utf8Char ch = NextUtf8(phrase, i);
        i += ch.len;
        ++cps;
        if (cps > 8) {
            return false;
        }
        const uint32_t cp = ch.cp;
        // Reject whitespace, control chars, and sentence/clause punctuation
        // so whole clauses never pollute the ASR vocabulary prompt.
        if (cp <= 0x20 || cp == 0x7F) {
            return false;
        }
        if (cp < 0x80) {
            switch (cp) {
            case ',':
            case ';':
            case ':':
            case '!':
            case '?':
            case '"':
            case '\'':
            case '(':
            case ')':
            case '[':
            case ']':
            case '{':
            case '}':
            case '/':
            case '\\':
                return false;
            default:
                break;
            }
        } else if ((cp >= 0x2000 && cp <= 0x206F) ||
                   (cp >= 0x3000 && cp <= 0x303F) ||
                   (cp >= 0xFF00 && cp <= 0xFF0F) ||
                   (cp >= 0xFF1A && cp <= 0xFF20) ||
                   (cp >= 0xFF3B && cp <= 0xFF40) ||
                   (cp >= 0xFF5B && cp <= 0xFF65)) {
            return false;
        }
    }
    return cps >= 2 && cps <= 8;
}

} // namespace

extern "C" {

int chewing_plus_abi_version(void) { return CHEWING_PLUS_ABI_VERSION; }

const char *chewing_plus_libchewing_pin(void) {
    return CHEWING_PLUS_LIBCHEWING_PIN;
}

chewing_plus_session *chewing_plus_new(const char *chewing_sys_path,
                                       const char *chewing_user_path) {
    ChewingContext *raw =
        chewing_new2(chewing_sys_path, chewing_user_path, nullptr, nullptr);
    if (!raw) {
        return nullptr;
    }
    auto *session = new Session();
    session->ctx.reset(raw);
    SeedModernPhrases(raw);
    session->opt.emojiPrefix = chewing_plus::EmojiPrefix::Parse(";;");
    session->opt.emojiDoubleTapMs = 300;
    session->englishTap.setWindowMs(300);
    session->plus.setPrecedingText(
        [session] { return session->applicationPrecedingText(); });
    session->applyOptions();
    session->applyEngine();
    chewing_set_candPerPage(raw, 10);
    chewing_set_addPhraseDirection(raw, 0);
    chewing_set_phraseChoiceRearward(raw, 1);
    chewing_set_autoShiftCur(raw, 0);
    chewing_set_spaceAsSelection(raw, 1);
    // Record the defaults; most match the engine state set above. The
    // ones the engine does not start with are applied.
    for (int i = 0; i < chewing_plus_setting_count(); i++) {
        chewing_plus_setting_info info;
        chewing_plus_setting_info_at(i, &info);
        session->settings[info.key] = info.default_value;
    }
    for (const char *key : {"fuzzy", "live_chars", "adaptive_suggestions"}) {
        ApplySetting(reinterpret_cast<chewing_plus_session *>(session), key);
    }
    session->refresh();
    return reinterpret_cast<chewing_plus_session *>(session);
}

void chewing_plus_free(chewing_plus_session *session) { delete S(session); }

void chewing_plus_set_callbacks(chewing_plus_session *session,
                                const chewing_plus_callbacks *callbacks) {
    if (!session) {
        return;
    }
    S(session)->cb = callbacks ? *callbacks : chewing_plus_callbacks{};
}

void chewing_plus_set_preceding_text(chewing_plus_session *session,
                                     chewing_plus_preceding_text_fn fn,
                                     void *user) {
    if (!session) {
        return;
    }
    S(session)->precedingFn = fn;
    S(session)->precedingUser = fn ? user : nullptr;
}

void chewing_plus_set_data_paths(chewing_plus_session *session,
                                 const char *emoji_builtin,
                                 const char *emoji_user,
                                 const char *english_builtin,
                                 const char *english_user) {
    if (!session) {
        return;
    }
    auto *s = S(session);
    if (emoji_builtin) {
        s->emojiBuiltin = emoji_builtin;
    }
    if (emoji_user) {
        s->emojiUser = emoji_user;
    }
    if (english_builtin) {
        s->englishBuiltin = english_builtin;
    }
    if (english_user) {
        s->englishUser = english_user;
    }
    s->reloadData();
}

void chewing_plus_set_suggestions(chewing_plus_session *session, int enabled,
                                  const char *path) {
    if (!session) {
        return;
    }
    auto *s = S(session);
    bool reload = path && s->phrasesPath != path;
    if (path) {
        s->phrasesPath = path;
    }
    s->suggestions = enabled != 0;
    s->settings["suggestions"] = s->suggestions ? "1" : "0";
    if (!s->suggestions) {
        s->phrases = std::make_shared<chewing_plus::PhraseIndex>();
        s->userPhrases = std::make_shared<chewing_plus::PhraseIndex>();
    } else {
        if (s->phrasesPath.empty()) {
            s->phrases = std::make_shared<chewing_plus::PhraseIndex>();
        } else if (reload || s->phrases->size() == 0) {
            s->phrases = chewing_plus::DataCache::phrases(s->phrasesPath);
        }
        if (!s->userPhrasesPath.empty()) {
            s->userPhrases =
                chewing_plus::DataCache::userPhrases(s->userPhrasesPath);
        }
    }
    s->refresh();
}

void chewing_plus_set_chars_path(chewing_plus_session *session,
                                 const char *path) {
    if (!session || !path) {
        return;
    }
    auto *s = S(session);
    s->charsPath = path;
    s->reloadChars();
    s->candCache.clear();
    s->refresh();
}

void chewing_plus_set_phrases_path(chewing_plus_session *session,
                                   const char *path) {
    if (!session || !path) {
        return;
    }
    auto *s = S(session);
    chewing_plus_set_suggestions(session, s->suggestions ? 1 : 0, path);
}

void chewing_plus_set_user_phrases_path(chewing_plus_session *session,
                                        const char *path) {
    if (!session || !path) {
        return;
    }
    auto *s = S(session);
    s->userPhrasesPath = path;
    if (s->suggestions && !s->userPhrasesPath.empty()) {
        s->userPhrases =
            chewing_plus::DataCache::userPhrases(s->userPhrasesPath);
    } else {
        s->userPhrases = std::make_shared<chewing_plus::PhraseIndex>();
    }
    s->refresh();
}

void chewing_plus_set_usage_path(chewing_plus_session *session,
                                 const char *path) {
    if (!session || !path) {
        return;
    }
    auto *s = S(session);
    if (s->usage) {
        s->usage->saveIfDirty(chewing_plus::UserHistory::nowSeconds(), true);
    }
    s->usagePath = path;
    s->usage = chewing_plus::DataCache::userHistory(s->usagePath);
    if (s->adaptiveSuggestions) {
        s->syncLibchewingUserPhrases();
    }
    s->candCache.clear();
    s->refresh();
}

void chewing_plus_clear_usage(chewing_plus_session *session) {
    if (!session) {
        return;
    }
    auto *s = S(session);
    if (s->usage) {
        s->usage->clear();
    }
    s->candCache.clear();
    s->refresh();
}

int chewing_plus_suggestion_count(const chewing_plus_session *session) {
    return session ? static_cast<int>(S(session)->sugg.size()) : 0;
}

const char *chewing_plus_suggestion(const chewing_plus_session *session,
                                    int index) {
    if (!session || index < 0 ||
        index >= static_cast<int>(S(session)->sugg.size())) {
        return nullptr;
    }
    return S(session)->sugg[index].c_str();
}

void chewing_plus_select_suggestion(chewing_plus_session *session, int index) {
    if (!session) {
        return;
    }
    auto *s = S(session);
    s->selectSuggestion(s->raw(), index);
    s->candCache.clear();
    s->refresh();
}

void chewing_plus_set_calculator(chewing_plus_session *session, int enabled) {
    if (!session) {
        return;
    }
    auto *s = S(session);
    s->opt.calculator = enabled != 0;
    s->settings["calculator"] = s->opt.calculator ? "1" : "0";
    s->applyOptions();
}

void chewing_plus_set_spacing(chewing_plus_session *session, int letters,
                              int digits) {
    if (!session) {
        return;
    }
    auto *s = S(session);
    s->opt.spaceLetters = letters != 0;
    s->opt.spaceDigits = digits != 0;
    s->settings["space_letters"] = s->opt.spaceLetters ? "1" : "0";
    s->settings["space_digits"] = s->opt.spaceDigits ? "1" : "0";
    s->applyOptions();
}

void chewing_plus_set_emoji_shortcode(chewing_plus_session *session,
                                      int enabled, const char *prefix,
                                      int double_tap_ms) {
    if (!session) {
        return;
    }
    auto *s = S(session);
    s->opt.emojiShortcode = enabled != 0;
    s->settings["shortcode"] = s->opt.emojiShortcode ? "1" : "0";
    if (prefix) {
        s->opt.emojiPrefix = chewing_plus::EmojiPrefix::Parse(prefix);
        s->settings["shortcode_prefix"] = prefix;
    }
    if (double_tap_ms > 0) {
        s->opt.emojiDoubleTapMs = double_tap_ms;
        s->settings["shortcode_tap_ms"] = std::to_string(double_tap_ms);
    }
    s->applyOptions();
    s->reloadData();
}

void chewing_plus_set_english(chewing_plus_session *session, int enabled,
                              int hint, const char *shortcut_label) {
    if (!session) {
        return;
    }
    auto *s = S(session);
    s->opt.english = enabled != 0;
    s->opt.englishHint = hint != 0;
    s->settings["english"] = s->opt.english ? "1" : "0";
    s->settings["english_hint"] = s->opt.englishHint ? "1" : "0";
    if (shortcut_label) {
        s->opt.englishShortcutLabel = shortcut_label;
    }
    s->applyOptions();
    s->reloadData();
}

void chewing_plus_set_english_hint_commit(chewing_plus_session *session,
                                          int enabled) {
    if (!session) {
        return;
    }
    auto *s = S(session);
    s->opt.englishHintCommit = enabled != 0;
    s->settings["english_hint_commit"] = s->opt.englishHintCommit ? "1" : "0";
    s->applyOptions();
}

void chewing_plus_set_english_combo(chewing_plus_session *session,
                                    int enabled) {
    if (session) {
        S(session)->englishCombo = enabled != 0;
    }
}

void chewing_plus_set_shift_toggle(chewing_plus_session *session, int enabled) {
    if (!session) {
        return;
    }
    auto *s = S(session);
    s->shiftToggle = enabled != 0;
    s->settings["shift_toggle"] = s->shiftToggle ? "1" : "0";
    s->shiftPending = false;
    if (!s->shiftToggle) {
        s->setAscii(false);
    }
}

int chewing_plus_ascii_mode(const chewing_plus_session *session) {
    return session && S(session)->asciiMode ? 1 : 0;
}

void chewing_plus_set_ascii_mode(chewing_plus_session *session, int enabled) {
    if (session) {
        S(session)->setAscii(enabled != 0);
    }
}

int chewing_plus_page(chewing_plus_session *session, int next) {
    return session && S(session)->page(next != 0) ? 1 : 0;
}

void chewing_plus_flush(chewing_plus_session *session, int mode) {
    if (session) {
        S(session)->flush(mode);
    }
}

void chewing_plus_set_english_double_tap(chewing_plus_session *session,
                                         int enabled, int window_ms) {
    if (!session) {
        return;
    }
    auto *s = S(session);
    s->englishDoubleTap = enabled != 0;
    if (window_ms > 0) {
        s->englishTap.setWindowMs(window_ms);
    }
    s->englishTap.reset();
}

void chewing_plus_set_sensitive(chewing_plus_session *session, int enabled) {
    if (!session) {
        return;
    }
    auto *s = S(session);
    const bool next = enabled != 0;
    if (s->sensitive == next) {
        return;
    }
    s->sensitive = next;
    s->applyAdaptiveOptions();
    if (s->sensitive) {
        // Drop an open Plus panel. The Chewing buffer is left alone; the
        // frontend resets the session when the client actually changes.
        s->plus.reset();
        s->englishTap.reset();
    }
    s->candCache.clear();
    s->refresh();
}

int chewing_plus_sensitive(const chewing_plus_session *session) {
    return session && S(session)->sensitive ? 1 : 0;
}

void chewing_plus_set_keyboard_layout(chewing_plus_session *session,
                                      const char *kb_name) {
    if (!session || !kb_name) {
        return;
    }
    auto *s = S(session);
    s->layout = kb_name;
    s->settings["keyboard_layout"] = kb_name;
    chewing_set_KBType(s->raw(), chewing_KBStr2Num(kb_name));
}

void chewing_plus_set_selection_keys(chewing_plus_session *session,
                                     const char *ten_keys) {
    if (!session || !ten_keys || std::strlen(ten_keys) < 10) {
        return;
    }
    auto *s = S(session);
    s->selKeys.assign(ten_keys, 10);
    s->settings["selection_keys"] = s->selKeys;
    int sel[10];
    for (int i = 0; i < 10; i++) {
        sel[i] = static_cast<unsigned char>(s->selKeys[i]);
    }
    chewing_set_selKey(s->raw(), sel, 10);
}

void chewing_plus_set_page_size(chewing_plus_session *session, int page_size) {
    if (!session || page_size < 1 || page_size > 10) {
        return;
    }
    auto *s = S(session);
    s->settings["page_size"] = std::to_string(page_size);
    chewing_set_candPerPage(s->raw(), page_size);
}

void chewing_plus_set_easy_symbol(chewing_plus_session *session, int enabled) {
    if (!session) {
        return;
    }
    auto *s = S(session);
    s->easySymbol = enabled != 0;
    s->settings["easy_symbol"] = s->easySymbol ? "1" : "0";
}

void chewing_plus_set_space_as_selection(chewing_plus_session *session,
                                         int enabled) {
    if (!session) {
        return;
    }
    auto *s = S(session);
    s->settings["space_as_selection"] = enabled ? "1" : "0";
    chewing_set_spaceAsSelection(s->raw(), enabled ? 1 : 0);
}

void chewing_plus_set_phrase_options(chewing_plus_session *session,
                                     int add_phrase_forward,
                                     int choice_backward,
                                     int auto_shift_cursor) {
    if (!session) {
        return;
    }
    auto *s = S(session);
    s->settings["add_phrase_forward"] = add_phrase_forward ? "1" : "0";
    s->settings["choice_backward"] = choice_backward ? "1" : "0";
    s->settings["auto_shift_cursor"] = auto_shift_cursor ? "1" : "0";
    ChewingContext *c = s->raw();
    chewing_set_addPhraseDirection(c, add_phrase_forward ? 0 : 1);
    chewing_set_phraseChoiceRearward(c, choice_backward ? 1 : 0);
    chewing_set_autoShiftCur(c, auto_shift_cursor ? 1 : 0);
}

int chewing_plus_key(chewing_plus_session *session,
                     const chewing_plus_key_event *event) {
    if (!session || !event) {
        return 0;
    }
    return S(session)->handle(*event);
}

int chewing_plus_toggle_english(chewing_plus_session *session) {
    if (!session) {
        return 0;
    }
    auto *s = S(session);
    if (!s->toggleEnglish()) {
        return 0;
    }
    s->candCache.clear();
    s->refresh();
    return 1;
}

void chewing_plus_insert_text(chewing_plus_session *session, const char *utf8) {
    if (!session || !utf8 || !utf8[0]) {
        return;
    }
    auto *s = S(session);
    if (s->sensitive) {
        return;
    }
    s->plus.insertDictation(s->raw(), utf8,
                            [s](const std::string &t) { s->commitText(t); });
    s->candCache.clear();
    s->refresh();
}

void chewing_plus_reset(chewing_plus_session *session) {
    if (!session) {
        return;
    }
    auto *s = S(session);
    ChewingContext *c = s->raw();
    s->plus.reset();
    s->englishTap.reset();
    s->symbolMenu = false;
    s->candCache.clear();
    s->bufferHasToneless = false;
    s->setEngineFuzzy(false);
    chewing_cand_close(c);
    chewing_clean_preedit_buf(c);
    chewing_clean_bopomofo_buf(c);
    chewing_Reset(c);
    s->refresh();
}

const char *chewing_plus_preedit(chewing_plus_session *session, size_t *cursor,
                                 size_t *highlight_start,
                                 size_t *highlight_length) {
    if (!session) {
        return nullptr;
    }
    auto *s = S(session);
    if (cursor) {
        *cursor = s->cursor;
    }
    if (highlight_start) {
        *highlight_start = s->hlStart;
    }
    if (highlight_length) {
        *highlight_length = s->hlLen;
    }
    return s->preedit.c_str();
}

const char *chewing_plus_aux(chewing_plus_session *session) {
    return session ? S(session)->aux.c_str() : nullptr;
}

int chewing_plus_panel(const chewing_plus_session *session) {
    return session ? S(session)->panelKind : CHEWING_PLUS_PANEL_NONE;
}

const char *chewing_plus_panel_input(const chewing_plus_session *session) {
    return session ? S(session)->panelInput.c_str() : nullptr;
}

int chewing_plus_candidate_count(const chewing_plus_session *session) {
    return session ? static_cast<int>(S(session)->cands.size()) : 0;
}

const char *chewing_plus_candidate(const chewing_plus_session *session,
                                   int index) {
    if (!session || index < 0 ||
        index >= static_cast<int>(S(session)->cands.size())) {
        return nullptr;
    }
    return S(session)->cands[index].text.c_str();
}

const char *chewing_plus_candidate_label(const chewing_plus_session *session,
                                         int index) {
    if (!session || index < 0 ||
        index >= static_cast<int>(S(session)->cands.size())) {
        return nullptr;
    }
    return S(session)->cands[index].label.c_str();
}

int chewing_plus_candidate_kind(const chewing_plus_session *session,
                                int index) {
    if (!session || index < 0 ||
        index >= static_cast<int>(S(session)->cands.size())) {
        return -1;
    }
    return S(session)->cands[index].kind;
}

void chewing_plus_select(chewing_plus_session *session, int index) {
    if (!session) {
        return;
    }
    auto *s = S(session);
    if (index < 0 || index >= static_cast<int>(s->cands.size())) {
        return;
    }
    const Candidate cand = s->cands[index];
    ChewingContext *c = s->raw();
    if (cand.kind == CHEWING_PLUS_CAND_PANEL) {
        s->plus.select(c, cand.index,
                       [s](const std::string &t) { s->commitText(t); });
    } else {
        s->selectChewing(c, cand.index, cand.text);
        s->commitAtOpeningBracket();
    }
    s->refresh();
}

int chewing_plus_setting_count(void) {
    return static_cast<int>(sizeof(kSettings) / sizeof(kSettings[0]));
}

int chewing_plus_setting_info_at(int index, chewing_plus_setting_info *out) {
    if (!out || index < 0 || index >= chewing_plus_setting_count()) {
        return 0;
    }
    const auto &row = kSettings[index];
    out->key = row.key;
    out->type = row.type;
    out->default_value = row.defaultValue;
    out->label_en = row.labelEn;
    out->label_zh = row.labelZh;
    return 1;
}

int chewing_plus_set_setting(chewing_plus_session *session, const char *key,
                             const char *value) {
    const SettingRow *row = FindSetting(key);
    if (!session || !row || !value) {
        return 0;
    }
    std::string normalized;
    if (row->type == CHEWING_PLUS_SETTING_BOOL) {
        normalized = ParseBool(value);
        if (normalized.empty()) {
            return 0;
        }
    } else if (row->type == CHEWING_PLUS_SETTING_INT) {
        int n = 0;
        if (!ParseInt(value, n)) {
            return 0;
        }
        normalized = std::to_string(n);
    } else {
        normalized = value;
    }
    S(session)->settings[row->key] = normalized;
    ApplySetting(session, row->key);
    return 1;
}

const char *chewing_plus_get_setting(chewing_plus_session *session,
                                     const char *key) {
    const SettingRow *row = FindSetting(key);
    if (!session || !row) {
        return nullptr;
    }
    auto *s = S(session);
    s->settingOut = s->settings[row->key];
    return s->settingOut.c_str();
}

int chewing_plus_get_view(chewing_plus_session *session,
                          chewing_plus_view *out) {
    if (!session || !out) {
        return 0;
    }
    auto *s = S(session);
    out->revision = s->revision;
    out->preedit = s->preedit.c_str();
    out->cursor = s->cursor;
    out->highlight_start = s->hlStart;
    out->highlight_length = s->hlLen;
    out->aux = s->aux.c_str();
    out->panel = s->panelKind;
    out->candidate_count = static_cast<int>(s->cands.size());
    out->suggestion_count = static_cast<int>(s->sugg.size());
    return 1;
}

const char *chewing_plus_take_commit(chewing_plus_session *session) {
    if (!session) {
        return nullptr;
    }
    auto *s = S(session);
    s->takenCommit = std::move(s->pendingCommit);
    s->pendingCommit.clear();
    return s->takenCommit.c_str();
}

char **chewing_plus_user_phrases(chewing_plus_session *session, size_t *count) {
    if (count) {
        *count = 0;
    }
    if (!session) {
        return nullptr;
    }
    auto *s = S(session);
    ChewingContext *c = s->raw();
    struct ScoredPhrase {
        std::string text;
        double score = 0.0;
        size_t chars = 0;
    };
    std::vector<ScoredPhrase> candidates;
    std::unordered_set<std::string> seen;
    const int64_t nowSec = chewing_plus::UserHistory::nowSeconds();
    auto addCandidate = [&](std::string phrase, bool explicitOverlay) {
        if (!IsVoiceHotword(phrase) || !seen.insert(phrase).second) {
            return;
        }
        double score =
            s->usage ? s->usage->boost(chewing_plus::UserHistory::Kind::Phrase,
                                       phrase, nowSec)
                     : 0.0;
        if (explicitOverlay) {
            score += 6.0;
        }
        if (!s->phrases || !s->phrases->containsText(phrase)) {
            // Proper nouns / domain terms missing from the static dictionary
            // benefit most from ASR hotword biasing.
            score += 2.0;
        }
        const size_t chars = CodePoints(phrase);
        candidates.push_back({std::move(phrase), score, chars});
    };

    // 1. User's explicit custom phrase file (plus-phrases-user.txt). Load via
    // DataCache so voice hotwords still pick up edits even when suggestions are
    // turned off.
    std::shared_ptr<const chewing_plus::PhraseIndex> overlay = s->userPhrases;
    if (!s->userPhrasesPath.empty()) {
        overlay = chewing_plus::DataCache::userPhrases(s->userPhrasesPath);
    }
    if (overlay && overlay->size() > 0) {
        for (auto &phrase : overlay->allTexts(2000)) {
            addCandidate(std::move(phrase), true);
        }
    }
    // 2. libchewing user dictionary phrases.
    if (chewing_userphrase_enumerate(c) == 0) {
        unsigned int plen = 0;
        unsigned int blen = 0;
        size_t scanned = 0;
        while (chewing_userphrase_has_next(c, &plen, &blen) && scanned < 2000) {
            std::string phrase(plen, '\0');
            std::string bopomofo(blen, '\0');
            if (chewing_userphrase_get(c, phrase.data(), plen, bopomofo.data(),
                                       blen) != 0) {
                break;
            }
            phrase.resize(std::strlen(phrase.c_str()));
            if (IsBuiltinModernPhrase(phrase)) {
                continue;
            }
            ++scanned;
            addCandidate(std::move(phrase), false);
        }
    }
    if (candidates.empty()) {
        return nullptr;
    }
    std::stable_sort(candidates.begin(), candidates.end(),
                     [](const ScoredPhrase &a, const ScoredPhrase &b) {
                         if (a.score != b.score) {
                             return a.score > b.score;
                         }
                         const bool aCompact = a.chars <= 5;
                         const bool bCompact = b.chars <= 5;
                         if (aCompact != bCompact) {
                             return aCompact;
                         }
                         return a.chars < b.chars;
                     });
    constexpr size_t kMaxVoicePhrases = 48;
    if (candidates.size() > kMaxVoicePhrases) {
        candidates.resize(kMaxVoicePhrases);
    }
    char **list = static_cast<char **>(
        std::calloc(candidates.size() + 1, sizeof(char *)));
    if (!list) {
        return nullptr;
    }
    for (size_t i = 0; i < candidates.size(); i++) {
        list[i] = strdup(candidates[i].text.c_str());
    }
    if (count) {
        *count = candidates.size();
    }
    return list;
}

void chewing_plus_free_strings(char **list) {
    if (!list) {
        return;
    }
    for (char **p = list; *p; ++p) {
        free(*p);
    }
    free(list);
}

} // extern "C"

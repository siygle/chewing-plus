新酷音 Plus：在新酷音上加入 emoji、計算機、英文模式與本機語音輸入。基於 [fcitx/fcitx5-chewing](https://github.com/fcitx/fcitx5-chewing) 與 libchewing 0.14。功能說明請看 [README](https://github.com/siygle/chewing-plus#readme)。

## 6.4.2

- **效能：修復切換選字上下頁明顯卡頓與凍結**：
  - 選字開啟時建立候選快取並改用虛擬翻頁，不再於每次翻頁時透過 `chewing_cand_string_by_index_static` 重複掃描所有候選詞，同時支援超過 500 個候選的深層翻頁。
  - 避免 `chewing_plus_set_sensitive` 與 `fcitx5` 狀態同步重複刷新候選清單，並修正 `ChewingCandidateList::nextCandidate()` 的生命週期（UAF）問題。
- **核心：改進免打聲調與精確聲調的選詞判斷邏輯**：
  - 內附 `libchewing` 新增 `LookupStrategy::FuzzyToneless` 查詢策略：完整音節輸入優先精確匹配無聲調音節，並對額外韻母展開加上軟懲罰，同時保留簡拼縮寫（如 `ㄍㄨ ㄇㄧ ㄉ ㄏㄨ ㄉ ㄅ` → `國民大會代表`）。
  - 輸入明確聲調（含空白鍵一聲）時自動切換為標準精確模式，不再被模糊查詢拉出無關音節的字詞。
  - 候選清單依已輸入音節進行精確過濾、收斂單次誤送造成的動態加權偏移，並內建補入台灣常用現代詞庫（`plus-phrases-modern.txt`）。

## 6.4.1

- **macOS：強化語音快捷鍵與連線穩定度**：
  - 維持按住說話（短按 < 0.25 秒自動取消），並確保無論正在辨識中或因放開事件掉包而卡住時，再次短按語音快捷鍵（或按 `Esc`）皆能立即取消並關閉提示窗。
  - 修正 `DispatchSourceRead` 關閉 fd 的競爭條件、斷線自動重連重試、取消後忽略遲到訊息，以及安裝升級／選單啟用語音時 `launchctl bootout` 與 `bootstrap` 的競爭問題。
- **核心：改善語音熱詞品質**：
  - 整合 `plus-phrases-user.txt` 與 `libchewing` 使用者詞庫，過濾長句與含標點項目，改依 `UserHistory` 常用度與專有名詞優先排序，不再盲目依最長字串塞進模型提示詞。
- **語音後端（voxkit）音訊品質與穩定度升級**（`5638287`）：
  - 以 Blackman 窗函數 Sinc 抗混疊重取樣取代線性降採樣（解決 48 kHz 麥克風高頻齒擦音混疊問題）並加入 DC-blocking 濾波器。
  - 放寬 Silero VAD 前後緩衝至 250 ms、結束收音尾音調整為 180 ms（`VOXKIT_TAIL_MS`），macOS Metal 詞彙表預設預算提高至 120 字；新增 CoreAudio 開麥重試、`I32` 音訊格式支援，以及新 `start` 立即中斷前輪辨識。

## 6.4.0

- **macOS：選字窗改為自繪，修正候選清單出現空白列**：
  - 系統內建的 IMKCandidates 會把部分候選列（連同數字標籤）畫成空白；改用與提示列相同做法的 AppKit 浮動面板逐列繪製，顯示在游標下方（有提示列時排在其下），支援滑鼠點選。
- **移除「候選字顯示 Emoji」**：
  - 候選清單不再插入「開心😊」這類 emoji 列，所有平台（fcitx5、IBus、macOS）的此設定一併移除，C ABI 拿掉 `chewing_plus_set_emoji` 與 `CHEWING_PLUS_CAND_EMOJI`。Emoji 請改用短碼（連按兩下 `;`，如 `;;smile`），短碼功能不變。

## 6.3.3

- **詞語建議不再出現不當詞彙**：自動完成（中華 → 中華民國）、字首展開（ㄍㄒㄈㄘ → 恭喜發財）與即時選字（ㄋ → 你 年 您）不再主動提示髒話、歧視用語與性相關俚語，清單見 `data/plus-blocklist.txt`（整詞比對，「印度支那」、「三小時」等一般詞不受影響）。這些詞仍可從候選窗正常選字打出；使用者自訂詞庫不受過濾。

## 6.3.2

- **macOS：左 Shift 中／英切換浮動提示視窗**（SYL-11）：
  - 單按左 Shift 切換中英模式時，在文字游標附近顯示獨立圓角浮動提示（「中」／「英」）並自動淡出，不再與提示列互蓋，亦修正透明視窗合成、`(0, 0)` 游標誤判與短暫焦點切換抖動問題。
- **macOS／核心：預組字與選字目標粗底線標示**（SYL-11）：
  - C ABI 展開 libchewing 候選窗時回報目標字詞範圍；macOS 以 IMK 子句樣式（`kTSMHiliteSelectedConvertedText`）為目前選字目標、游標所在字元與輸入中注音加上粗底線，清楚標示編輯位置。
- **核心：候選字自適應學習排序修正**（SYL-11）：
  - 同步 `adaptive_suggestions` 與密碼欄位保護至 libchewing `autoLearn`／詞頻排序，並以 `UserHistory` Frecency 跨頁加權手動選過的候選字；macOS 連線池改為僅保留 1 個閒置工作階段，避免使用者詞頻檔互相覆寫。
- **語音後端（voxkit）移植 [Hex](https://github.com/anomalyco/hex) v3.7.0+ 改善**（`07cf877`）：
  - 長句停頓分段最佳化（12 秒／650 ms、滿 18 秒 480 ms、尾端靜音上限 80 ms、固定整段噪底不截尾音、過濾穩定低噪嘶聲、切點大小寫／句點修復、切點前問號整段重辨識；#3187、#3392、#3404、#3456、#3582）。
  - 靜音防幻覺：Qwen3-ASR 無語音時略過詞彙表，Silero VAD 未偵測語音時濾除常見靜音幻覺短語（#3185、#3575）。
  - 英文辨識與英譯大小寫後處理：補齊句首大寫、修正代名詞 `I`/`I'm` 等與句中連接詞誤大寫，同時保留程式碼、URL、路徑與自訂詞彙（#3221）。
  - 藍牙耳機 HFP 切換靜音等待與前導裁切（#3282、#3522）、Linux PipeWire/PulseAudio 輸入源指定（`VOXKIT_INPUT_DEVICE`，#3567）、`HF_ENDPOINT` HTTPS 鏡像支援（#3353）。
  - macOS 預設啟用 Metal 加速，並導入 iGPU 8 秒實測比對與 `gpu-failures.json` 健康記憶（#3504、#3542）。

## 6.3.1

- **macOS：改善「雙擊右 Shift」英文快速插入在網頁（如 x.com）的穩定度**（SYL-10）：
  - 以 IOKit 左右裝置修飾鍵遮罩精準判斷右 Shift 按下與放開，避免左右鍵重疊誤判，並保留合成事件的相容回退。
  - 重構單一修飾鍵雙擊偵測狀態機（時間窗放寬至 `0.4s`）：忽略 `modifierFlags` 未變化的重複 release 與 `keyCode == 0` 雜訊事件、容忍前一次 release 掉包後的再次點擊恢復，並於焦點切換或快速鍵變更時重置狀態。
  - 追蹤組字狀態（`hasMarkedText`），透過 `flagsChanged` 提交英文提示後不再多送一次冗餘 `setMarkedText("")`，並補上 `commitComposition(_:)` 同步網頁編輯器結束組字。

## 6.3.0

- **貼上的文字放進括號裡**：打出開頭括號或引號（「『（【《〈〔｛“‘）時，連同前面組好的字立即送出，接著不論用 Ctrl+V、Omarchy 的 Super+V、滑鼠中鍵或剪貼簿管理員貼上，文字都會接在括號後面。可在設定關閉（fcitx5：`PlusBracketCommit`；IBus 設定程式：「打出開頭括號（「『（【《“）時立即送出，貼上的文字會在括號內」）。括號打在組字區中間、密碼欄位、或 Plus 面板開著時不會提早送出。
- **貼上前先送出組字區**：組字區還有字時按 Ctrl+V、Ctrl+Shift+V 或 Shift+Insert，會先送出組字區，再交給應用程式貼上，貼上的文字不再跑到前面。
- **語音：中英夾雜更準**（移植自 [Hex](https://github.com/anomalyco/hex) #3137）：Qwen3-ASR 不再強制指定中文，句中的英文詞會保留英文；詞彙改用模型的詞彙清單（最多 24 個），並濾掉模型在靜音或句首句尾把詞表念回來的內容。
- **語音：中英排版**：中文字之間不留空格、中文句子用全形標點、中英文之間加一個空格；網址、路徑、指令參數、版本號、`第10行`、`3個` 不會被拆開。可用 `VOXKIT_CJK_SPACING=0` 關閉。
- **語音：長句更快出字**（Hex #3077）：按住超過 10 秒時，在說話停頓處先辨識已錄好的部分，放開後只剩最後一段。22 秒的中英混合語句，放開到出字從約 3.9 秒縮短到 1.4 秒。可用 `VOXKIT_PAUSE_CHUNKS=0` 關閉。
- **語音：可選下載 Qwen3-ASR 1.7B**：「語音模型…」視窗多了準確度較高的 1.7B 模型（約 2.2 GB，執行約需 2 GB 記憶體）。預設仍是 0.6B，要不要換由你決定。
- **語音詞彙不再收進整句話**（Hex #3135）：含中文標點或超過 8 個中日文字的內容不會被當成詞彙。
- **升級內附 libchewing 至 0.14.0-rc.3**（上游尚未打標籤，釘選 `9856979e`）：修正組字區混有英文或符號時可能當機的問題、記錄手動改選的字作為之後選字參考，詞庫資料更新至 v2026.12.2。使用者歷史檔多了一段修正紀錄；若降回舊版，舊版會略過這段，其他紀錄不受影響。

## 6.2.0

- **動態建議排序（Frecency）**：詞語補全、字首注音展開與邊打邊列字會依個人使用頻率與近期使用紀錄自動微調排序，同時自動匯入 `libchewing` 使用者詞庫。紀錄存於 `~/.local/share/chewing-plus/plus-usage.tsv`（macOS 為 `~/Library/Application Support/ChewingPlus/plus-usage.tsv`），密碼／敏感輸入欄位絕不記錄。
- **使用者自訂詞庫覆蓋層**：支援 `plus-phrases-user.txt` 熱重載，不需重編索引即可即時擴充詞語建議與字首展開。
- **中文詞庫大幅擴充**：整合麥克注音（MIT）與 175 條現代台灣常用詞，內建建議詞庫由 128,973 筆擴增至 **154,224 筆**。
- **英文辨識字典升級擴充**：升級至 SCOWL/ESDB size 60（US + hacker）並併入策展的現代科技、AI、開發工具、常見品牌與台灣地名／企業詞彙，英文字典由 71,686 筆擴增至 **91,282 筆**。
- **跨平台核心清理與修正**：macOS 語音開始時同步傳入使用者詞彙、切焦點與切換中英改用安全 flush（不再誤送 Return）；`Shift+1..9` 選詞邏輯統一收斂至共用核心；優化 Top-K 建議挑選與零配置版本雜湊；統一三平台個人資料目錄路徑。

## 6.1.2

- **Linux 語音模型視窗**：GTK4 + libadwaita，對齊 macOS。畫面分成「語音辨識模型」與「翻譯模型」兩區，可下載、續傳、取消、刪除、檢查與切換；HY-MT 等受限模型須先勾選同意授權。語音服務沒開時改走離線 CLI。
- **怎麼開啟**：fcitx5 輸入法選單「語音模型…」、設定裡的模型管理按鈕，或應用程式「新酷音 Plus 語音模型」。IBus 設定程式也改從「語音模型…」打開同一個視窗。
- **升級後可用空間**：舊的語音服務不會回報可用空間時，視窗顯示「可用空間 未知」而不是 0 B。安裝升級會嘗試重新啟動目前使用者的 voxkit；若沒有自動重啟，請執行 `systemctl --user restart voxkit.service`。
- **其他修正**：刪除使用中模型的錯誤提示會在重新整理、下一個成功操作或數秒後消失；下載進行中時，其他卡片的「刪除」也會停用；離線管理模式的「目前選擇」與語音服務使用同一組設定。

## 6.1.1

- **macOS 語音翻譯**：安裝檔內含翻譯外掛 `libvoxkit-mt.dylib`。使用前請在輸入法選單勾選「語音翻譯」，並在「語音模型…」同意 HY-MT 授權後下載模型。
- **語音模型管理視窗**：可從輸入法選單「語音模型…」或「新酷音 Plus 語音模型」開啟。畫面分成「語音辨識模型」與「翻譯模型」兩區，並顯示目前選用的模型；可下載、續傳、取消、刪除、檢查與切換。語音服務沒開時改走離線 CLI。
- **翻譯模型須先同意授權**：HY-MT 等受限模型不再在第一次翻譯時自動下載。須先在模型視窗勾選同意，或使用 CLI `--accept-license`。未同意時會先送出原文並提示。
- **翻譯快捷鍵可自訂**：macOS「快速鍵…」視窗固定顯示「語音翻譯（按住說話）」列，功能尚未開啟時也可先設定；與語音或英文快捷鍵衝突時會警告。輸入法選單的「語音翻譯」會附上目前快捷鍵。
- **修正 macOS 安裝檔版本號**：先前功能測試包把應用程式標成 0.1，可能讓系統繼續跑舊的輸入法。現在應用程式與套件都標 6.1.1。

## 6.1.0

- **實驗性語音翻譯**：按住翻譯鍵說話，用本機 HY-MT1.5 模型翻譯後送出。預設關閉；翻譯外掛是另外的選用套件 `chewing-plus-translate`。
- **翻譯快捷鍵可自訂**：設定方式跟聽寫鍵一樣，fcitx5、IBus、macOS 都支援。預設 Linux 是右 Ctrl、macOS 是右 Cmd。跟聽寫鍵或右 Shift 衝突時會拒絕或警告。
- **IBus**：錄音中不再吞掉其他按鍵；按住不到 250 ms 會取消。
- **辨識模型備援**：偏好的 qwen3-asr-0.6b 不在時，改用已安裝的模型。
- **翻譯模型不在時先送出原文**，並在背景下載。`voxkit translate` 同樣退回原文並以 exit 3 結束，加 `--wait` 時會等下載完再翻。
- **英文句子含空格時整句送出**。
- **Arch**：`replaces=` 涵蓋官方的 `libchewing` 和 `fcitx5-chewing`；修正 `install-arch.sh`。
- **文件**：說明怎麼放大 Linux 的候選和提示視窗字型。
- **已知限制**：macOS 的翻譯外掛還沒編譯驗證，也還沒打包；兩個模型都載入時記憶體約 2 GB；HY-MT 的授權排除歐盟、英國和南韓；譯文前面不會自動加空格。

## 6.0.3

- **修正 Omarchy 預設鍵盤選項下雙擊右 Shift 無效**：在 `shift:both_capslock_cancel` 下，右 Shift 放開時 keysym 會變成 Caps_Lock，快捷鍵對不到。改為同時以實體鍵碼辨識 Shift（右 Shift 62、左 Shift 50），單擊 Shift 與 Caps Lock 行為不變。
- **雙擊間隔改用按鍵事件時間戳**：先前以 fcitx5 讀到事件的到達時間計時，合成器忙碌、按鍵一次送達時，一次快速雙擊會被誤判成超時。改用合成器附在事件上的時間戳（32 位元溢位以環繞相減處理；前端未附時間戳則仍用到達時間）。
- **除錯日誌**：雙擊放開時以 `chewing` 類別記錄 hold、gap、window 與時間戳。fcitx5 5.1.23 請用 `fcitx5 --verbose=default=5,chewing=5`（`FCITX_LOG` 無效）。

## 6.0.2

- **英文快速插入前後都加空白**：在中文後面用英文快速插入（預設雙擊 Shift）時，英文前面也會補上空白（例如「你好 GitHub」），避免中英相接。前面已是空白、英文、數字或標點則不加，避免疊兩個空白。
- **升級內附 libchewing**：釘選上游 `v0.14.0-rc.2`（`1bfcde90`）。詞庫資料更新至 v2026.11.22，使用者詞庫／歷史紀錄內部實作調整，並新增選項 `chewing.keep_invalid_zhuyin`。
- **文件**：組建所需 Rust 最低版本更正為 1.95（與上游一致）。

## 6.0.1

- **修正免打聲調搭配使用者詞庫的選詞異常**：升級內附 `libchewing` 至上游最新 `v0.14.0-rc.1-17-gdad3241`（`dad32411`），修正開啟免打聲調時，若使用者詞庫（`user_dict.csv`）存有多字詞，輸入單一音節可能誤匹配成多字詞（例如 `ㄕㄜˋ` 直接變成「設計」）的問題。
- **IBus**：修復連按兩下右 Shift 切換英文模式。
- **文件與倉庫**：更名為 `chewing-plus`，補齊三平台說明。

## 6.0.0

新酷音 Plus 從這一版起獨立編號，不再跟著 fcitx5-chewing 的版號（之前是 5.1.13-plus.1～4）。從 5.1.13-plus.x 可直接升級。

**打字更順：免打聲調、邊打邊列字**（所有平台預設開啟）
- 免打聲調：打下一個聲母時自動選字，例如 ㄋㄧㄏㄠㄇㄚ 加空白 → 你好嗎。照樣打聲調也可以。
- 邊打邊列字：每打一個注音符號，浮動清單就列出最可能的字，例如 ㄋ → 年、您、你…；ㄋㄧ → 你、妳、泥…，用 Shift+1～9 選取。
- 字首注音和英文提示在免打聲調下也能正常使用（例如 你 + ㄍㄒㄈㄘ → 你恭喜發財）。

**詞語建議**
- 字首注音兩個就會比對，例如 ㄇㄇ → 密碼、買賣、媽媽…；門檻可在設定調整（預設 2）。

**三個平台用同一份核心**
- fcitx5、IBus、macOS 的按鍵處理、設定與詞庫都在共用核心；fcitx5 原本的 `chewing.conf` 設定全部保留。
- IBus 單按左 Shift 切換中／英（面板顯示「中」／「英」）；fcitx5 使用內建的「暫時切換輸入法」鍵。
- 所有設定由同一份清單定義，IBus 設定程式與 macOS 選單由清單自動產生。

**效能**
- 詞語建議與單字詞庫預先編譯並記憶體映射，載入不到 1 ms。
- 各輸入欄位共用詞庫；macOS 輸入法開啟所有 Plus 功能、正在輸入時約 30 MB。

**一個安裝檔**
- Linux 改成每個輸入框架一個安裝檔（`chewing-plus-fcitx5`、`chewing-plus-ibus`），跟 macOS 一樣裝一次就好；取代原本的四個套件。
- 語音改為預設不啟用，在設定（或 macOS 安裝程式／輸入法選單）勾選「啟用語音」才會啟動。

**之前的 5.1.13-plus.1～4**：macOS 可以安裝與正常打字（#7）、Plus 功能開關與快速鍵、語音繁體輸出、詞語建議、選單列「中／英」。

## 下載

| 平台 | 檔案 |
|---|---|
| Arch Linux（fcitx5） | `chewing-plus-fcitx5-*.pkg.tar.zst` |
| Arch Linux（IBus） | `chewing-plus-ibus-*.pkg.tar.zst` |
| macOS（Apple Silicon） | `ChewingPlus-*-macos-arm64.pkg` |

每個平台只要一個安裝檔，內含 libchewing 0.14、輸入法、詞庫與語音服務。`SHA256SUMS` 是所有檔案的校驗碼。

## 安裝：Arch Linux

依你用的輸入框架擇一安裝，會取代系統的 `libchewing`（0.13）與 `fcitx5-chewing`：

```bash
# 已有官方 libchewing / fcitx5-chewing 或舊的 *-plus 套件時，請用輔助腳本
# （`pacman -U --noconfirm` 對衝突提示會答 N，升級會被略過）：
sudo packaging/release/install-arch.sh chewing-plus-fcitx5-*.pkg.tar.zst
sudo packaging/release/install-arch.sh chewing-plus-ibus-*.pkg.tar.zst
# IBus 裝完執行 ibus restart，在 IBus 設定加入「新酷音 Plus」
```

從套件庫 `pacman -Syu` 升級時，`replaces=` 會自動取代官方 `libchewing` / `fcitx5-chewing` 以及舊的 `libchewing-plus`、`fcitx5-chewing-plus`、`ibus-chewing-plus`、`fcitx5-voxkit`（預設答 Y）。本機 `pacman -U` 仍會詢問，請答 `y`，或改用上面的腳本。不要手動 `pacman -Rdd libchewing fcitx5-chewing fcitx5-voxkit …`：已安裝 chewing-plus-* 時，那些名稱只是 provides，卸載會失敗。兩個安裝檔互斥，切換框架時改裝另一個就好。

**語音輸入預設不啟用**（模型載入後語音服務約佔 260 MB 記憶體）。要用時：
- fcitx5：設定 → 新酷音 → 勾選 `Voice: enable dictation`
- IBus：在「新酷音 Plus」設定程式打開「啟用語音」
- 或在終端機執行 `systemctl --user enable --now voxkit.service`（關閉：`disable --now`）

第一次使用前要下載語音模型（約 850 MB），可在設定或 `/usr/libexec/chewing-plus-models menu` 操作。從舊版升級時，已啟用的語音維持啟用。

免打聲調與邊打邊列字在所有平台預設開啟；其他 Plus 功能在 Linux 預設關閉：fcitx5 在「設定 → 新酷音 → 設定」開啟 `Plus:` 開頭的選項；IBus 用「新酷音 Plus」設定程式開啟。

## 安裝：macOS

需要 macOS 13 以上、Apple Silicon。套件**沒有經過 Apple 簽章與公證**，Gatekeeper 會擋下來。

1. 對 `.pkg` 按右鍵 → 打開；若仍被擋，到「系統設定 → 隱私權與安全性」按「強制打開」。
2. 安裝程式會自動註冊並啟用輸入法。輸入法選單（選單列右上角）應該會出現「新酷音 Plus」。
3. 如果沒有出現：**登出再登入**，然後到「系統設定 → 鍵盤 → 文字輸入 → 輸入方式 → 編輯… → ＋」，選左側「繁體中文」，右側找到「新酷音 Plus」加入。
4. 還是找不到時，在終端機執行：

   ```bash
   "/Library/Input Methods/ChewingPlus.app/Contents/MacOS/ChewingPlus" --register
   ```

   輸出 `enable im.chewing.inputmethod.ChewingPlus.Bopomofo: ok` 代表已註冊。

Plus 功能在 macOS 預設開啟，可從選單列的輸入法選單個別關閉。

**語音輸入預設不啟用。** 安裝程式的「自訂」畫面有「啟用語音」選項，勾選後安裝完就會啟動語音服務；也可以之後從輸入法選單的「啟用語音」開啟或關閉。模型載入後語音服務約佔 260 MB 記憶體。從舊版升級時，已啟用的語音維持啟用。預設語音快速鍵是按住右 Option 說話，可在「快速鍵…」修改。

語音輸入需要 Homebrew 的 OpenCC（`brew install opencc`）做繁體轉換，沒有安裝時會輸出簡體；第一次錄音時要允許麥克風權限。

## 已知限制

- macOS 版已在實機測試；Linux 版（fcitx5 改寫、IBus 中／英切換、IBus 設定視窗）已通過自動測試，但尚未在真實桌面上完整驗證。
- 免打聲調時，最後一個音節要等下一個聲母或空白鍵才會轉換。
- 從舊版升級的 macOS 使用者，`/Library/Input Methods` 可能留有舊 ID 的副本，可執行 `macos/uninstall.sh` 清除後重裝。
- macOS 套件未簽章、未公證。
- Linux 套件只提供 Arch Linux x86_64。

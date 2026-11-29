# Phase v3.3 详细规格：在线市场封面/试听流媒体提取、HTTP Range 断点续传引擎与已装谱面一键批量更新

覆盖版本：`v3.3.0`（通道：`stable`，版本钩子升级：`minor`）。

---

## 1. 服务端 `.sakura` 媒体派生提取、ETag 缓存与 HTTP `Range` 断点续传协议 (`server/src/zip_validator.ts`, `server/src/storage/types.ts`, `server/src/storage/sqlite_adapter.ts`, `server/src/app.ts`)

### 1.1 上传即时提取与存量包懒加载回填 (`server/src/zip_validator.ts`, `server/src/storage/sqlite_adapter.ts`)
- **归档媒体解析与魔数安全校验 (`server/src/zip_validator.ts`)**：
  - 在既有 `validateSakuraPackage()` 与 `extractZipEntries()` 基础上新增纯函数 `extractSakuraMediaAssets(zipBuf: Buffer)`，并在 `ValidatedSakuraPackage` 中补充媒体摘要字段：
    ```ts
    export interface ExtractedMediaAsset {
      buffer: Buffer;
      mimeType: string;
      extension: string;
      etag: string;
    }

    export interface ExtractedSakuraMedia {
      cover: ExtractedMediaAsset | null;
      preview: ExtractedMediaAsset | null;
      previewStartMs: number;
    }
    ```
  - **封面图定位与格式校验**：
    - 优先读取 `info.json` 中的 `cover` / `cover_image` / `background` 路径（经 `isSafeArchivePath` 校验防目录穿越），未显式声明时依次探测同级目录下的 `cover.png`、`cover.jpg`、`cover.jpeg`、`cover.webp`、`bg.png`、`bg.jpg`；
    - 校验单文件大小上限（`<= 8 MB`）及二进制文件头魔数（PNG `89 50 4E 47`、JPEG `FF D8 FF`、WebP `RIFF....WEBP`），生成强校验 `ETag`（`"<sha256前32位>"`）。
  - **试听音频提取与轻量流生成**：
    - 优先读取 `info.json` 中的 `preview_file` / `music` / `audio` 字段及 `preview_start_ms`（缺省为 `0`），回退探测 `preview.ogg`、`music.ogg`、`audio.ogg`、`song.ogg`、`music.mp3`、`music.wav`、`music.flac`；
    - 校验音频魔数（`OggS`、`ID3` / MPEG 帧同步头、`RIFF....WAVE`、`fLaC`）与体积上限（`<= 48 MB`）；
    - 若服务端宿主环境可用 `ffmpeg` 且原音频体积超过 `1.5 MB`，上传阶段从 `preview_start_ms` 起截取 `22s` 高潮片段（首尾施加 `350 ms` 淡入淡出，编码为 `44100 Hz` 双声道 Vorbis `-q:a 4`）持久化为轻量 `preview.ogg`；若宿主环境无 `ffmpeg`（如轻量容器或无头单测环境），直接无损持久化归档内提取的原音频流与对应 MIME，保证零外部强依赖下 100% 确定性可用。
- **SQLite 幂等列迁移与历史包 Lazy-Access 自动回填 (`server/src/storage/sqlite_adapter.ts`)**：
  - 启动时通过 `PRAGMA table_info(market_charts)` 幂等补齐列：`has_cover`、`cover_mime`、`cover_ext`、`cover_etag`、`has_preview`、`preview_mime`、`preview_ext`、`preview_etag`、`preview_start_ms`。
  - 派生资产统一落盘于数据目录 `market_media/<chart_id>/cover.<ext>` 与 `market_media/<chart_id>/preview.<ext>`（先写 `.tmp` 后执行原子 `fs.renameSync`）。
  - **存量谱面懒加载回填**：当访问既有历史上传谱面的 `/cover` 或 `/preview` 且派生文件尚未生成时，`SqliteStorageAdapter` 自动从已存储的 `.sakura` 包体执行一次即时解包、落盘缓存并更新数据库行，实现存量数据零停机平滑升级。
  - `serializeMarketChart()` 向下兼容追加 `has_cover`、`cover_url`（`/api/v1/market/charts/:id/cover`）、`has_preview`、`preview_url`（`/api/v1/market/charts/:id/preview`）与 `preview_start_ms` 字段。

### 1.2 封面缓存、试听音频流与 HTTP `Range` 断点续传接口 (`server/src/app.ts`)
- **`GET /api/v1/market/charts/:id/cover`（ETag 强缓存封面图）**：
  - 返回 `Content-Type`、`Content-Length`、`ETag: "<cover_etag>"` 与 `Cache-Control: public, max-age=86400, stale-while-revalidate=604800`；
  - 命中请求头 `If-None-Match` 时直接返回 `304 Not Modified` 空响应体；谱面不存在或包内无封面时返回 `404` JSON。
- **`GET /api/v1/market/charts/:id/preview`（云端试听音频流）**：
  - 输出对应音频字节流与精确 `Content-Type`（`audio/ogg`、`audio/mpeg`、`audio/wav`、`audio/flac`）、`Content-Length`、`ETag: "<preview_etag>"`、`Accept-Ranges: bytes`；
  - 同时支持 `If-None-Match` -> `304 Not Modified` 与 `Range: bytes=start-end` -> `206 Partial Content` 分段流式拉取。
- **`GET /api/v1/market/charts/:id/download`（标准 RFC 9110 `Range` 断点续传，并保持既有 `/api/v1/charts/:id/download` 路由同构兼容与 `HEAD` 支持）**：
  - 固定返回响应头：`Accept-Ranges: bytes`、`ETag: "<packageSha256>"`、`X-Sakura-Sha256: <packageSha256>`、`Content-Type: application/octet-stream`、`Content-Disposition: attachment; filename="<id>.sakura"`。
  - **分段范围解析规则**：
    1. 未携带 `Range` 头：返回 `200 OK`、`Content-Length: <total>` 与完整包字节流，谱面下载量 `+1`；
    2. 携带 `If-Range` 且与当前 `"<packageSha256>"` 不匹配：忽略 `Range`，回退返回 `200 OK` 全量最新包体，防止谱师更新包体后客户端发生跨版本半包错位拼接；
    3. 携带合法 `Range: bytes=start-end`（完整支持 `bytes=N-M`、`bytes=N-` 及后缀 `bytes=-K`）：返回 **`206 Partial Content`**、`Content-Range: bytes <start>-<end>/<total>`、`Content-Length: <end - start + 1>` 及对应闭区间切片数据（仅当 `start === 0` 时累加下载计数）；
    4. 越界或格式非法的 `Range`（如 `start >= total`、`start > end`）：返回 **`416 Range Not Satisfiable`** 与 `Content-Range: bytes */<total>`。

---

## 2. 客户端流式分块下载、`.part` + `.part.meta` 断点续传与 SHA-256 校验引擎 (`src/net/http_client.*`, `src/net/api_client.*`, `src/core/updater.*`)

### 2.1 分块流式接收通道与通用续传状态机 (`src/net/http_client.h` / `src/net/http_client.cpp`)
- **`IHttpTransport` 流式分块扩展**：
  - 在 `HttpRequest` 中扩展可选流式响应头回调 `onHeaders` 与数据块回调 `onChunk`：
    ```cpp
    using HttpHeadersCallback = std::function<bool(int statusCode,
        const std::vector<std::pair<std::string, std::string>>& headers)>;
    using HttpChunkCallback   = std::function<bool(const std::uint8_t* data, std::size_t size)>;
    ```
  - 当指定 `onChunk` 时，`WinHttpTransport` 以 `64 KB` 固定缓冲循环调用 `WinHttpReadData` 直接流式写盘，不再将数十 MB 的归档全量驻留于 `HttpResponse::body` 内存；`MockHttpTransport` 同步支持按分块粒度驱动 `onHeaders` / `onChunk` 及模拟中途断网，供单元测试无网络验证全部分支。
- **`.part` + `.part.meta` 通用断点续传器 (`DownloadFileResumable`)**：
  - 在 `sakura::net` 中实现并编入 `sakura-game-logic`：
    ```cpp
    struct ResumableDownloadOptions
    {
        std::string                  url;
        std::filesystem::path        destPath;
        std::string                  expectedSha256;
        std::vector<std::pair<std::string, std::string>> extraHeaders;
        int                          timeoutMs      = 20000;
        int                          maxAutoRetries = 3;
        std::shared_ptr<CancelToken> cancelToken;
        std::function<void(std::uint64_t downloadedBytes, std::uint64_t totalBytes)> onProgress;
    };

    struct ResumableDownloadResult
    {
        bool          ok                      = false;
        bool          cancelled               = false;
        bool          resumedFromPart         = false;
        bool          restartedOnETagMismatch = false;
        int           httpStatus              = 0;
        std::uint64_t totalBytes              = 0;
        std::string   etag;
        std::string   computedSha256;
        std::string   error;
    };

    ResumableDownloadResult DownloadFileResumable(
        IHttpTransport& transport,
        const ResumableDownloadOptions& options);
    ```
  - **侧车元数据与容错安全机制**：
    1. **双文件结构**：未完成载荷写入 `<destPath>.part`，断点状态原子持久化于 `<destPath>.part.meta`（JSON 严格包含 `etag`、`url`、`downloaded_bytes`、`total_bytes`、`expected_sha256`）。启动时核对 `.part` 真实磁盘字节数 `diskBytes`：若 `meta.url != options.url` 则归零重下；若异常断电导致 `diskBytes != meta.downloaded_bytes`，以 `std::min(diskBytes, meta.downloaded_bytes)` 截断对齐并修正元数据。
    2. **断网自动 `Range` 续传**：当 `downloaded_bytes > 0` 时自动发送 `Range: bytes=<downloaded_bytes>-`（若 `etag` 非空同步附带 `If-Range: <etag>`）；若传输中途遭遇网络闪断（`IsNetworkError()`），保留已写入的 `.part` 进度并按指数退避自动重连，从最新 `downloaded_bytes` 无缝续传。
    3. **ETag 不匹配安全重启（ETag Mismatch Restart Safety）**：若服务端返回 `206` 但响应 `ETag` 与 `meta.etag` 不一致或 `Content-Range` 起点偏移失配，或服务端因远端文件更新返回 `200 OK`，客户端立即丢弃旧 `.part`、以覆写模式从字节 `0` 重新写入并更新 `meta.etag`，严防新旧字节混拼。
    4. **终态 SHA-256 强校验与原子落盘**：全部字节接收完毕后计算完整 `.part` 的 SHA-256（核对 `expectedSha256` 或响应头 `X-Sakura-Sha256`）；哈希失配时立即删除 `.part` 与 `.part.meta` 并返回校验错误；校验一致后原子重命名 `.part` -> `destPath` 并清理 `.part.meta`。若用户主动取消（`CancelToken`），保留有效 `.part` 与 `.part.meta` 供下次秒级续传。

### 2.2 市场 `.sakura` 下载与 `Updater` 自更新双链路统一复用 (`src/net/api_client.*`, `src/core/updater.*`)
- **谱面市场下载链路 (`src/net/api_client.*`)**：
  - `APIClient::DownloadAndInstallChart()` 与 `DownloadMarketChartById()` 优先请求 `/api/v1/market/charts/:id/download`（遇旧服 `404` 自动回退 `/api/v1/charts/:id/download`），调用 `DownloadFileResumable` 流式下载至 `Paths::User("cache/market_downloads")` 下的 `<id>.sakura`；
  - 实时进度同步汇报至 `TopBar` 后台传输胶囊与 `SceneMarket` 进度条，SHA-256 通过后安全解压安装至本地曲库。
- **`Updater` 客户端自更新链路 (`src/core/updater.*`)**：
  - `Updater::DownloadAndStageUpdate()` 先获取并解析 `SHA256SUMS.txt` 中的权威哈希，随后复用同一 `DownloadFileResumable` 将便携包 `.zip` 或安装包 `setup.exe` 流式拉取至 `stagingDir`（共享 `.part` + `.part.meta` 断点续传、ETag 变更重下保护与终态 SHA-256 门禁），彻底解决大型更新包弱网中途断流需从头重下的痛点。

---

## 3. `SceneMarket` 封面磁盘 LRU、云端无缝预听与已装谱面一键批量更新 (`src/scene/scene_market.*`, `src/net/api_client.*`)

### 3.1 异步封面缩略图加载与磁盘 LRU 缓存 (`Paths::User("cache/market_covers")`)
- **磁盘 LRU 缓存管理**：
  - 缓存目录：`Paths::User("cache/market_covers")`，保存 `<chart_id>.img` 与 `lru_index.json`（记录 `etag`、`size_bytes`、`last_used_seq`），配额上限为 **`256` 张图片或 `64 MB`**，超限时按 LRU 顺序自动驱逐最旧封面文件；重复请求携带 `If-None-Match` 实现 `304` 零流量复用。
- **主线程安全纹理解码与全归一化渲染**：
  - 后台工作线程仅执行 HTTP 拉取与磁盘缓存读写，通过 `APIClient::PostMainCallback`（配合 `m_alive` 生命周期守卫）在主线程创建圆角缩略图纹理；列表卡片左侧与右侧详情头图均按 `0.0~1.0` 相对比例绘制，加载期间显示流光占位底板，无封面条目回退至 `VisualStyle::GetDefaultCoverTexture()`。

### 3.2 自动/一键云端试听流与 `AudioManager::CrossfadeMusic` 融合 (`Paths::User("cache/market_previews")`)
- **试听音频磁盘 LRU 缓存**：
  - 缓存目录：`Paths::User("cache/market_previews")`，配额上限为 **`96` 首试听音频或 `192 MB`**，按 `<chart_id>_<etag前12位>.<ext>` 命名并自动淘汰超限旧缓存。
- **防抖自动试听与一键起停交互**：
  - 在 `SceneMarket` 选中 `hasPreview == true` 的市场谱面时经 `0.35s` 防抖自动发起后台预听拉取（同时在右侧详情区提供 `▶ 试听预览 / ■ 停止试听` 显式按钮支持一键即刻切换）；快速切行时通过 `CancelToken` 立即取消上一未完成请求；
  - 试听文件就绪后直接调用 `AudioManager::GetInstance().CrossfadeMusic(cachedPreviewPath, startSec, loopStartSec, loopEndSec, 280)` 实现 `280 ms` 双碟无缝交叉淡入与 `22s` 高潮段循环预听；退出 `SceneMarket` 返回主菜单体系时自动调用 `AudioManager::EnsureMenuBgm()` 平滑恢复大厅夜樱环境音。

### 3.3 `一键更新已装谱面` 批量版本检测与队列更新器 (`src/scene/scene_market.*`)
- **待更新状态汇总**：
  - 对比本地曲库已安装市场谱面的 `package_sha256` / `content_hash` 与云端最新目录元数据，自动统计全部处于 `MarketInstallState::UpdateAvailable` 的谱面集合；
  - 在 `SceneMarket` 顶栏新增 **`一键更新已装谱面`** 按钮（存在可更新项时高亮展示 `一键更新已装谱面 (N)` 徽章，无待更新项时显示置灰态 `已装谱面均为最新`）。
- **串行断点续传队列与成绩无损覆盖**：
  - 点击后按队列依次执行流式断点下载、SHA-256 核验与原位覆盖安装（严格保留本地 `chart_id` 目录、历史最佳成绩、收藏状态与自定义曲单引用），实时显示 `正在更新 K / N · XX%` 总进度并在全部完成后弹出汇总 `Toast` 通知。

---

## 4. 并行子智能体切分与 `v3.3.0` 验收清单

### 4.1 互斥文件域并行建议
1. **服务端媒体提取与 Range 协议域**：独占 `server/src/zip_validator.ts`、`server/src/storage/types.ts`、`server/src/storage/sqlite_adapter.ts`、`server/src/app.ts`、`server/tests/*`。
2. **客户端 HTTP 流式传输与断点续传域**：独占 `src/net/http_client.h`、`src/net/http_client.cpp`、`src/core/updater.h`、`src/core/updater.cpp`。
3. **客户端市场 API 与磁盘 LRU 缓存域**：独占 `src/net/api_client.h`、`src/net/api_client.cpp`。
4. **谱面市场场景 UI、云端试听与批量更新域**：独占 `src/scene/scene_market.h`、`src/scene/scene_market.cpp`。
5. **单测、在线验证门禁与文档域**：独占 `tests/test_v330_market_preview_and_range.cpp`、`tests/CMakeLists.txt`、`src/core/online_verifier.*`、`doc/*`。

### 4.2 门禁验收标准
- `server/tests/` 验证 `.sakura` 上传即时提取与懒加载回填、`/cover` 的 `ETag` / `304` 缓存、`/preview` 音频流响应，以及 `/download` 的 `Accept-Ranges: bytes`、`206 Partial Content`、`416` 越界拦截与 `If-Range` 失配回退 `200`。
- `tests/test_v330_market_preview_and_range.cpp`（编入 `SakuraTests`）验证：
  1. 模拟网络中途断流后基于 `.part` + `.part.meta` 自动发送 `Range` 完成 `206` 续传拼接并通过 SHA-256 校验；
  2. 模拟远端 `ETag` 更新时安全丢弃旧 `.part` 从头重下，零数据错位；
  3. 模拟损坏包体被终态 SHA-256 校验精准拦截并清理残留临时文件；
  4. 验证 `Updater` 自更新包断点续传复用，以及 `market_covers` / `market_previews` 磁盘 LRU 超限淘汰行为。
- 本地 Release 构建、全量 `ctest`、`Sakura.exe --smoke-test` 与 `Sakura.exe --verify-online`（端到端核验 `/api/v1/market/charts/:id/cover`、`/preview` 及 `Range` `206` 分段下载）全绿。
- 通过 `autopilot_release.py --release --target-tag v3.3.0 --channel stable --bump minor` 完成双产物打包发布与在线服同步。

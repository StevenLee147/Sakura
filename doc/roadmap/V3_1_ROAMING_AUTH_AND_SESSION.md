# Phase v3.1 详细规格：全域漫游凭据保险箱、启动串行会话自愈与双端令牌容错加固

覆盖版本：`v3.1.0`（通道：`stable`，版本钩子升级：`minor`）。

---

## 1. 背景与现状痛点剖析

`v2.1.0` 引入了物理隔离的 `auth_session.json` 与双令牌机制，但在跨目录便携版升级、冷启动并发请求、网络抖动重试与服务端重启场景下，仍存在四类导致登录态意外丢失的根因：

1. **便携版解压新目录或安装版/便携版混用时丢失凭据**：便携版压缩包内含 `portable.txt`，启动时仅读写当前目录下的 `./userdata/config/auth_session.json`。玩家每次下载新版本 `.zip` 解压到新文件夹运行，或在同一台电脑的安装版（`%APPDATA%/Sakura/Sakura`）与便携版之间切换时，本地目录为空，导致已登录账号与保存的 MRU 槽位全部“蒸发”；同时 `src/main.cpp` 的旧版工作目录存档迁移列表仅包含 `config/settings.json` 与 `data/sakura.db`，遗漏了 `config/auth_session.json`。
2. **冷启动状态误判与并发竞争**：`APIClient::LoadFromConfig()` 在 `accessToken` 为空或已过期时，未充分识别有效 `refreshToken` 或已记住的加密登录凭据，存在过早落入 `AuthState::SessionExpired` 的风险；且 `App::Initialize()` 同时异步触发 `RefreshProfileAsync()` 与 `SyncCloudSaveAsync()`，未先完成令牌续期便并发携带旧令牌请求接口。
3. **Refresh Token 轮换零宽限期与生产服重启密钥漂移**：服务端 `POST /api/v1/auth/refresh` 此前一旦旋转旧 `refresh_token_hash` 便立即使旧哈希彻底失效，客户端偶发超时重传或双进程并发刷新会直接收到 `401 session_expired` 并清空本地令牌；此外 `server/deploy-systemd.sh` 未在 `/srv/sakura-online/.env` 中持久化固定 `SAKURA_JWT_SECRET`，一旦环境变量缺失或重建服务导致密钥变化，存量已签发 JWT 会集体失效。
4. **主菜单遗留重复账号弹窗**：`v2.3.0` 已引入全场景统一的 `TopBar` + `AccountDrawer`，但 `SceneMenu` 仍残留旧版 `m_showAccountModal` 及其整套输入框/按钮逻辑，造成入口割裂与状态同步冗余，且缺少显式的「记住登录（过期自动重登）」开关。

`v3.1.0` 从全域漫游双写、启动串行会话自愈、服务端 60s 刷新宽限窗与持久化密钥、以及 UI 抽屉归一化四个维度彻底消除非预期掉线。

---

## 2. 全域漫游凭据保险箱与双路原子落盘 (`src/core/auth_store.h` / `src/core/auth_store.cpp` & `src/main.cpp`)

### 2.1 全域漫游路径解析与单测绝对隔离契约
- **全域漫游保险箱默认路径**：
  - Windows 平台（`#ifdef _WIN32`）：优先解析环境变量 `APPDATA`，拼接为 `%APPDATA%/Sakura/Sakura/config/auth_session.json`。
  - 非 Windows 平台（面向 `ci-linux` 单测环境）：当启用漫游路径且未设置覆盖变量时，回退至 `$XDG_CONFIG_HOME/Sakura/Sakura/config/auth_session.json` 或 `$HOME/.config/Sakura/Sakura/config/auth_session.json`。
- **环境变量覆盖（`SAKURA_ROAMING_AUTH_PATH`）**：
  - 若环境变量 `SAKURA_ROAMING_AUTH_PATH` 非空：
    - 当值为 `"0"`、`"false"` 或 `"off"`（大小写不敏感）时，显式禁用全域漫游读写；
    - 否则将其作为全域漫游凭据文件的完整路径（用于集成测试与 `--verify-online` 沙箱重定向）。
- **单元测试零污染隔离铁律（CRITICAL）**：
  - 当通过构造函数 `AuthStore(customStorePath)` 或 `SetCustomStorePath(customStorePath)` **显式指定了非空 `customStorePath` 时**，除非调用方同时调用 `SetCustomRoamingStorePath(...)` 或显式设置了有效的 `SAKURA_ROAMING_AUTH_PATH` 环境变量，否则**默认自动禁用漫游路径同步**（`ResolveRoamingStorePath()` 返回空路径）。
  - 该约束确保所有既有与新增单元测试在临时目录实例化 `AuthStore` 或 `APIClient` 时，**100% 绝不读取、污染或覆盖宿主机真实的 `%APPDATA%/Sakura/Sakura/config/auth_session.json`**。

### 2.2 新版便携包无缝自动导入与双路原子写入
- **自动漫游导入与多端槽位合并（`AuthStore::Load`）**：
  1. 解析主存储路径 `primaryPath = ResolveStorePath()`（便携版为 `./userdata/config/auth_session.json`，安装版为 `%APPDATA%/Sakura/Sakura/config/auth_session.json`）与漫游路径 `roamingPath = ResolveRoamingStorePath()`。
  2. 当 `roamingPath` 非空且与 `primaryPath` 物理路径不同（`std::filesystem::weakly_canonical` 归一化比较）时：
     - **全新解压便携版场景**：若 `primaryPath` 不存在或无有效活跃会话，而 `roamingPath` 存在有效会话/账号槽位，自动将漫游保险箱中的活跃会话与 `savedAccounts` 无损导入内存，并立即通过 `sakura::utils::AtomicWrite` 回写至便携目录 `./userdata/config/auth_session.json`。
     - **双端均存在记录场景**：按 `userId` 合并两处 `savedAccounts`（同一 `userId` 保留 `lastUsedAt` 更新的一方，合并后按 `lastUsedAt` 降序截断至 `MAX_SAVED_ACCOUNTS = 5`）；活跃会话取两侧 `profile.lastUsedAt` 更新且具备有效凭据的一方，随后执行双路同步落盘。
- **双路原子写入（`AuthStore::SaveUnlocked`）**：
  - 每次 `UpsertActiveSession`、`UpdateProfileMetadata`、`SetRememberPassword`、`ClearActiveTokensKeepIdentity`、`ClearActiveSession`、`SwitchToSavedAccount` 或 `RemoveSavedAccount` 触发保存时：
    1. 先调用 `sakura::utils::AtomicWrite(primaryPath, jsonPayload)` 写入主存储路径；
    2. 若漫游同步处于激活状态且 `roamingPath != primaryPath`，自动创建父目录并调用 `sakura::utils::AtomicWrite(roamingPath, jsonPayload)` 同步更新漫游保险箱（漫游目录偶发权限失败仅记录 `LOG_WARN` 不阻塞主路径返回）。

### 2.3 加密密码记住登录扩展与结构定义
```cpp
namespace sakura::core
{

struct SavedAccountEntry
{
    std::string userId;
    std::string username;
    bool        isGuest                = true;
    double      totalPP                = 0.0;
    double      sakuraRating           = 0.0;
    std::string danBadge;
    std::string serverUrl;
    std::string encryptedAccessToken;  // dpapi:<base64> 或 obf:<base64>
    std::string encryptedRefreshToken; // dpapi:<base64> 或 obf:<base64>
    bool        rememberPassword       = false;
    std::string encryptedPassword;     // 仅 rememberPassword==true 且非游客时以 dpapi:/obf: 密文存储
    long long   expiresAt              = 0;
    long long   lastUsedAt             = 0;
};

struct AuthSessionData
{
    std::string                    serverUrl        = "https://steven-lee.tech:233";
    std::string                    activeUserId;
    std::string                    accessToken;
    std::string                    refreshToken;
    bool                           rememberPassword = false;
    std::string                    password;        // 仅内存态按需解密持有，落盘一律走 encryptedPassword
    long long                      expiresAt        = 0;
    SavedAccountEntry              profile;
    std::vector<SavedAccountEntry> savedAccounts;
};

} // namespace sakura::core
```
- **新增/扩展 `AuthStore` 接口**：
  - `void SetCustomRoamingStorePath(std::filesystem::path customRoamingPath);`
  - `std::filesystem::path ResolveRoamingStorePath() const;`
  - `void SetRememberPassword(bool remember, std::string_view plaintextPassword = {});`
- **安全红线**：
  - 磁盘 JSON 字段名采用 `remember_password`（布尔）与 `encrypted_password`（密文字符串），**严禁在任何 JSON 节点或日志中写入明文密码**；
  - 当 `isGuest == true` 或 `rememberPassword == false` 时，`encryptedPassword` 必须强制置空并在双路落盘时立即擦除；
  - 当玩家执行 `UpgradeGuest(username, password)` 或 `ChangePassword(oldPwd, newPwd)` 成功且当前开启了 `rememberPassword` 时，自动使用新密码重新加密更新 `encryptedPassword`。

### 2.4 `src/main.cpp` 旧版目录存档迁移补全
- 在 `src/main.cpp` 的旧版安装目录迁移循环中补齐 `"config/auth_session.json"`：
  ```cpp
  if (capture.empty())
      for (const char* relative : {"config/settings.json", "config/auth_session.json", "data/sakura.db"})
      {
          if (!fs::exists(userRoot / relative) && fs::exists(original / relative))
          {
              fs::create_directories((userRoot / relative).parent_path());
              fs::copy_file(original / relative, userRoot / relative);
          }
      }
  ```

---

## 3. 客户端 `APIClient` 会话韧性与串行自愈引导 (`src/net/api_client.h/.cpp` & `src/core/app.cpp`)

### 3.1 修复 `LoadFromConfig()` 冷启动认证状态判定
- `APIClient::LoadFromConfig()` 从 `AuthStore` 加载会话后，按以下确定性状态机设置初始 `m_authState`：
  1. 若 `activeUserId` 为空：`AuthState::Unauthenticated`；
  2. 若 `activeUserId` 非空：
     - 检查是否持有未过期的 `accessToken`，**或**持有非空 `refreshToken`，**或**（`!profile.isGuest && session.rememberPassword && !session.password.empty()`）：
     - 只要满足以上任一可恢复条件，一律进入 **`AuthState::AuthenticatedOffline`**（此时 `IsAuthenticated()` 返回 `true`，UI 正常展示玩家昵称、段位与 Rating，绝不误报「登录已过期」）；
     - 仅当 `accessToken` 为空/已过期、且 `refreshToken` 为空、且无可用的自动重登加密密码时，才进入 `AuthState::SessionExpired`。

### 3.2 单飞续期与静默自动重登 (`RefreshSession()` & 401 自动恢复)
- 引入互斥锁 `m_sessionRenewMutex` 保证并发请求触发续期时的单飞合并（Single-Flight Renewal）：
  1. **优先 Refresh Token 轮换**：若 `refreshToken` 非空，调用 `POST /api/v1/auth/refresh`。成功则原子更新内存与 `AuthStore`（含漫游双写），置为 `AuthState::AuthenticatedOnline`。
  2. **Refresh 失效时的加密凭据静默重登兜底**：若 `POST /api/v1/auth/refresh` 明确返回 HTTP `401`（如超过 90 天未上线或服务端会话表清理），检查当前账号是否为正式账号且 `rememberPassword == true` 且解密出的 `password` 非空：
     - 若满足，自动静默发起一次 `POST /api/v1/auth/login`（携带 `profile.username` 与解密密码）；
     - 若静默重登成功，签发全新双令牌并写入 `AuthStore`（保留 `rememberPassword = true` 与密文密码），业务调用方无感继续执行原请求！
     - 若静默重登亦返回 HTTP `401` / `403`（例如用户在其他设备修改了密码），清除该槽位失效的 `encryptedPassword` 并调用 `ClearActiveTokensKeepIdentity()` 转入 `AuthState::SessionExpired`。
  3. **网络异常与 5xx 严格保活**：若续期或静默重登遇到网络断连/超时（`statusCode == 0`）或网关/服务端临时错误（`statusCode >= 500` 或 `429`），**严禁清空任何本地令牌或密码密文**，保持 `AuthState::AuthenticatedOffline` 等待下次联网自愈。

### 3.3 启动串行会话引导管线 `BootstrapSession()` / `BootstrapSessionAsync()`
- 在 `APIClient` 中新增结构与方法：
  ```cpp
  struct BootstrapSessionResult
  {
      bool            ok            = false;
      bool            reloggedIn    = false;
      AuthState       authState     = AuthState::Unauthenticated;
      int             flushedCount  = 0;
      CloudSyncResult cloudSync;
      std::string     error;
  };

  BootstrapSessionResult BootstrapSession(bool runCloudSync = true);
  void BootstrapSessionAsync(bool runCloudSync = true,
                             std::function<void(BootstrapSessionResult)> cb = {});
  void SetRememberPassword(bool remember, const std::string& plaintextPassword = {});
  bool GetRememberPassword() const;
  ```
- **`BootstrapSession(bool runCloudSync)` 严格串行四步曲**：
  1. **Step 1 — 令牌可用性保障**：若当前未登录则直接返回；若 `accessToken` 为空、已过期或距过期不足 `24` 小时，先同步执行 `RefreshSession()`（内含 Refresh 401 后的静默自动重登兜底）；
  2. **Step 2 — 档案刷新与在线确认**：调用 `RefreshProfile()`（若返回 401 则触发一次强制 `RefreshSession()` 后重试 `RefreshProfile()`），同步最新 `totalPP`、`sakuraRating`、`danBadge`；若网络不可达则安全停留在 `AuthenticatedOffline` 并结束后续联网步骤；
  3. **Step 3 — 离线队列冲刷**：在确认持有新鲜有效 JWT 后，调用 `FlushPendingActions()` 将离线积压的成绩、道场段位记录与每日挑战记录优先推送上云，防止后续拉取云存档时产生新旧覆盖逆序；
  4. **Step 4 — 云端存档双向同步**：当 `runCloudSync == true` 时调用 `SyncCloudSave()` 拉取多端成绩、成就与道场进度。
- **`src/core/app.cpp` 启动流程改造**：
  - 移除原先分散且相互竞态的 `RefreshProfileAsync()` 与 `SyncCloudSaveAsync()` 两次独立异步调用；
  - 在 `Database` 与 `AchievementManager` 初始化就绪后，统一调用一次 `APIClient::GetInstance().BootstrapSessionAsync(Config::GetInstance().Get<bool>("online.auto_cloud_sync", true), ...)`，当 `cloudSync.scoresPulled + cloudSync.achievementsPulled > 0` 时弹出原有的云端恢复成功 Toast。

---

## 4. 服务端 60 秒令牌轮换宽限期与持久化 JWT 密钥 (`server/`)

### 4.1 `auth_sessions` 幂等列迁移 (`server/src/storage/sqlite_adapter.ts` & `types.ts`)
- 在 `SqliteAdapter` 初始化迁移中检查 `PRAGMA table_info(auth_sessions)`，幂等追加两列与索引（对已有生产库 100% 无损兼容）：
  ```sql
  ALTER TABLE auth_sessions ADD COLUMN grace_until INTEGER DEFAULT NULL;
  ALTER TABLE auth_sessions ADD COLUMN successor_token_hash TEXT DEFAULT NULL;
  ```
- 内存存储适配器（若启用双模测试）同步维护相同的 `graceUntil` 与 `successorTokenHash` 字段，保证双模行为一致。

### 4.2 60 秒 Refresh Token 轮换宽限窗 (`REFRESH_GRACE_WINDOW_SEC = 60`)
- **正常首次轮换**：
  - 当 `POST /api/v1/auth/refresh` 收到有效未吊销的 `refresh_token`（`revoked_at IS NULL && expires_at > now`）时，在单个 SQLite 事务内：
    1. 生成新 `refresh_token`（哈希为 `newHash`）并插入新 `auth_sessions` 行（有效期 `now + 90 * 86400`）；
    2. 将旧会话行更新为 `revoked_at = now, grace_until = now + 60, successor_token_hash = newHash`；
    3. 签发最新 7 天 `token`（JWT）并返回 `{ ok: true, token, refresh_token, expires_at, user }`。
- **宽限期内的并发/重试请求容错**：
  - 若收到的 `refresh_token` 命中一条 `revoked_at IS NOT NULL` 的记录，检查是否同时满足：
    - `grace_until !== null && now <= grace_until && successor_token_hash !== null`；
    - 且 `successor_token_hash` 指向的后继会话行当前仍有效（`revoked_at IS NULL && expires_at > now`）。
  - **若满足宽限条件**：绝不返回 401，而是在同一事务内平滑轮换该后继会话（生成新的后继 `refresh_token` 更新链路，保持原旧行的 `grace_until` 上限不被无限顺延），签发全新 7 天 JWT `token`、有效 `refresh_token`、`expires_at` 与最新 `user` 档案并返回 `200 OK`。
  - **超出宽限期或主动吊销**：
    - 超过 `grace_until` 后的重放请求正常返回 HTTP `401`（`code: "session_expired"`）；
    - `POST /api/v1/auth/logout` 与 `POST /api/v1/auth/change-password` 吊销会话时，显式写入 `revoked_at = now, grace_until = NULL, successor_token_hash = NULL`，确保用户主动退出或改密立即生效、无任何宽限窗口。

### 4.3 生产环境持久化 `SAKURA_JWT_SECRET` (`server/deploy-systemd.sh` & `server/src/index.ts`)
- **`server/deploy-systemd.sh` 加固**：
  1. 维护持久化环境文件 `ENV_FILE="${APP_DIR}/.env"`（权限 `chmod 600`）；
  2. 若 `ENV_FILE` 不存在或未包含非空的 `SAKURA_JWT_SECRET=` 行，使用 `node -e "console.log(require('node:crypto').randomBytes(32).toString('hex'))"` 生成 64 位十六进制高熵密钥写入 `ENV_FILE`（一旦生成，后续每次自动部署永远保留该密钥不覆盖）；
  3. 自动创建幂等的 systemd drop-in `/etc/systemd/system/sakura-online.service.d/env.conf`：
     ```ini
     [Service]
     EnvironmentFile=-/srv/sakura-online/.env
     ```
  4. 执行 `sudo systemctl daemon-reload` 后重启 `sakura-online.service`，彻底杜绝服务重启或版本升级后因密钥回退默认值而导致全服玩家掉线。
- **`server/src/index.ts` 兜底加载**：
  - 启动时若 `process.env.SAKURA_JWT_SECRET` 未注入，按顺序尝试读取 `SAKURA_SERVER_DATA_DIR/.env` 或服务根目录 `.env` 中的 `SAKURA_JWT_SECRET`，最后才回退本地开发默认密钥。

---

## 5. 主菜单旧弹窗清理与 `AccountDrawer` 记住登录开关 (`src/scene/scene_menu.*`, `src/ui/account_drawer.*`)

### 5.1 移除 `SceneMenu` 遗留 `m_showAccountModal`
- 从 `src/scene/scene_menu.h` 与 `src/scene/scene_menu.cpp` 中彻底移除旧版重复的登录弹窗状态与控件：
  - 删除 `m_showAccountModal`、`SetupAccountModal()`、`OpenAccountModal()`、`CloseAccountModal()`、`UpdateAccountModalLayout()`、`RefreshAccountCapsuleText()` 及专属的旧版弹窗输入框/按钮成员；
  - `SceneMenu` 中所有需要引导登录或查看账号的交互入口（顶部 `m_topBar` 账号胶囊、未登录点击需要鉴权的快捷提示等）统一调用 `m_topBar->OpenAccountDrawer()`。

### 5.2 `AccountDrawer` 新增「记住登录（过期自动重登）」`Toggle`
- 在 `src/ui/account_drawer.h` / `src/ui/account_drawer.cpp` 中集成 `sakura::ui::Toggle` 控件 `m_toggleRememberLogin`（严格遵循 `0.0~1.0` 相对归一化布局坐标）：
  - 文案：`记住登录（过期自动重登）`，新建会话/输入登录表单时默认处于开启状态（`true`）；
  - **登录 / 注册 / 游客转正时**：若开关开启，将密码通过 `AuthStore` DPAPI/`obf:` 加密持久化至当前会话与 MRU 槽位；若开关关闭，仅保存双令牌而不落盘加密密码；
  - **已登录正式账号状态下**：开关实时反映当前账号的 `rememberPassword` 状态；玩家在抽屉中手动关闭该开关时，立即调用 `APIClient::GetInstance().SetRememberPassword(false)` 擦除本地与漫游保险箱中的 `encryptedPassword`（保留当前有效令牌不断线）；
  - **已保存账号 MRU 槽位展示**：在最多 5 个保存槽位行内，对已具备有效续期凭据/自动重登保护的账号渲染简洁状态标签（如 `自动续期`），切换槽位时走 `SwitchSavedAccountAsync`（自动串联 Refresh / 静默重登），仅在彻底无凭据时预填用户名聚焦密码框。

---

## 6. 互斥子智能体文件域划分与门禁验收标准

### 6.1 并行子智能体互斥文件白名单（Disjoint Subagent Scopes）
1. **Subagent 1（全域漫游保险箱核心域）**：独占修改 `src/core/auth_store.h`、`src/core/auth_store.cpp`。
2. **Subagent 2（客户端会话自愈与启动引导域）**：独占修改 `src/net/api_client.h`、`src/net/api_client.cpp`、`src/core/app.cpp`。
3. **Subagent 3（服务端宽限窗与持久化部署域）**：独占修改 `server/src/storage/types.ts`、`server/src/storage/sqlite_adapter.ts`、`server/src/app.ts`、`server/src/index.ts`、`server/deploy-systemd.sh`、`server/tests/server.test.ts`。
4. **Subagent 4（统一账号抽屉与主菜单清理域）**：独占修改 `src/ui/account_drawer.h`、`src/ui/account_drawer.cpp`、`src/scene/scene_menu.h`、`src/scene/scene_menu.cpp`。
5. **Subagent 5（单测、旧目录迁移与在线 E2E 门禁域）**：独占新增 `tests/test_v310_roaming_auth_resilience.cpp`，修改 `tests/CMakeLists.txt`、`src/main.cpp`。

### 6.2 自动化门禁验收清单
1. **跨平台 C++ 单元测试（`tests/test_v310_roaming_auth_resilience.cpp` 纳入 `SakuraTests`，Windows MSVC 与 `ci-linux` 双绿）**：
   - **测试隔离断言**：显式传入 `customStorePath` 时 `ResolveRoamingStorePath()` 为空，绝不触碰宿主机真实 `%APPDATA%`；
   - **便携版自动漫游导入与双写断言**：通过 `SetCustomRoamingStorePath` / `SAKURA_ROAMING_AUTH_PATH` 模拟旧版已登录漫游保险箱，验证全新空白便携目录 `Load()` 自动导入活跃账号与 MRU 槽位并原子落盘，后续更新与退出双路同步生效；
   - **加密密码生命周期断言**：验证 `rememberPassword` 开启时磁盘 JSON 仅含 `dpapi:` / `obf:` 密文且零明文泄露，关闭开关或退出移除槽位时立即擦除密文，改密后自动同步新密文；
   - **冷启动离线保活与串行自愈断言**：验证 `accessToken` 为空但含 `refreshToken` 或加密密码时 `LoadFromConfig()` 进入 `AuthState::AuthenticatedOffline`（绝不误判 `SessionExpired`）；通过 `MockHttpTransport` 验证 `BootstrapSession()` 严格按「续期/401 静默重登 → 刷新档案 → 冲刷离线队列 → 云存档同步」顺序执行，且在断网（`statusCode=0`）与 `503` 错误下 100% 保留本地凭据。
2. **服务端单测（`npm --prefix server test`）**：
   - 验证 `auth_sessions` 幂等迁移、`POST /api/v1/auth/refresh` 在 60 秒宽限期内并发/重复提交刚轮换的旧 `refresh_token` 均成功返回 `200 OK` 与有效新 JWT；
   - 验证超过 60 秒宽限期后重放旧令牌返回 `401 session_expired`，以及 `logout` / `change-password` 立即清除宽限窗口。
3. **实机冒烟与端到端在线门禁（`Sakura.exe --smoke-test --verify-play` & `Sakura.exe --verify-online`）**：
   - `SceneMenu` 无遗留弹窗冲突，`TopBar::AccountDrawer` 渲染与交互正常；
   - `RunVerifyOnline` 新增 `v3.1.0` 专项闭环：模拟便携版新目录通过 `SAKURA_ROAMING_AUTH_PATH` 无感继承登录态、验证服务端 60s Refresh 宽限重放与 Refresh 吊销后的加密密码静默自动重登全链路通过。

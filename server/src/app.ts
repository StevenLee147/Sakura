import crypto from "node:crypto";
import { Context, Hono } from "hono";
import { cors } from "hono/cors";
import {
  generateRefreshToken,
  hashPassword,
  hashRefreshToken,
  JwtPayload,
  REFRESH_TOKEN_TTL_SEC,
  signJwtWithExpiry,
  verifyJwt,
  verifyPassword,
} from "./auth.js";
import {
  calculateStageSP,
  computeChartRating,
  computeDailyChallenge,
  computeSeasonSpec,
  evaluateSeasonTier,
  REFRESH_GRACE_WINDOW_SEC,
} from "./storage/sqlite_adapter.js";
import {
  ArenaRoomRecord,
  CloudAchievementRecord,
  CloudCourseRecord,
  CloudScoreRecord,
  IStorageAdapter,
  LeaderboardEntry,
  MarketChartItem,
  ScoreSubmission,
  UserRecord,
} from "./storage/types.js";
import type { ArenaWsHub } from "./ws_hub.js";

export {
  calculateStageSP,
  computeChartRating,
  computeDailyChallenge,
  computeSeasonSpec,
  evaluateSeasonTier,
  REFRESH_GRACE_WINDOW_SEC,
};

function serializeLeaderboardEntry(e: LeaderboardEntry) {
  return {
    rank: e.rank,
    score_id: e.scoreId,
    user_id: e.userId,
    username: e.username,
    dan_badge: e.danBadge,
    score: e.score,
    accuracy: e.accuracy,
    max_combo: e.maxCombo,
    grade: e.grade,
    pp: e.pp,
    sakura_rating: e.sakuraRating,
    is_full_combo: e.isFullCombo,
    is_all_perfect: e.isAllPerfect,
    has_replay: e.hasReplay,
    played_at: e.playedAt,
  };
}

function serializeMarketChart(c: MarketChartItem) {
  return {
    id: c.id,
    chart_slug: c.chartSlug,
    uploader_id: c.uploaderId,
    uploader_name: c.uploaderName,
    title: c.title,
    artist: c.artist,
    charter: c.charter,
    description: c.description,
    bpm: c.bpm,
    min_level: c.minLevel,
    max_level: c.maxLevel,
    tags: c.tags,
    difficulties: c.difficulties.map((d) => ({
      name: d.name,
      level: d.level,
      chart_file: d.chartFile,
      note_count: d.noteCount,
    })),
    package_sha256: c.packageSha256,
    content_hash: c.contentHash,
    package_size: c.packageSize,
    downloads: c.downloads,
    rating_avg: c.ratingAvg,
    rating_count: c.ratingCount,
    my_rating: c.myRating ?? null,
    has_cover: Boolean(c.hasCover),
    cover_url: c.hasCover ? "/api/v1/market/charts/" + c.id + "/cover" : "",
    has_preview: Boolean(c.hasPreview),
    preview_url: c.hasPreview ? "/api/v1/market/charts/" + c.id + "/preview" : "",
    preview_start_ms: c.previewStartMs ?? 0,
    created_at: c.createdAt,
    updated_at: c.updatedAt,
  };
}

const MARKET_MEDIA_CACHE_CONTROL = "public, max-age=86400, stale-while-revalidate=604800";

type ParsedByteRange =
  | { ok: true; start: number; end: number }
  | { ok: false };

function parseHttpByteRange(rangeHeader: string, totalLength: number): ParsedByteRange {
  if (totalLength <= 0) return { ok: false };
  const trimmed = rangeHeader.trim();
  if (!/^bytes=/i.test(trimmed)) return { ok: false };
  const spec = trimmed.slice(6).trim();
  if (!spec || spec.includes(",")) return { ok: false };
  const m = /^(\d*)-(\d*)$/.exec(spec);
  if (!m) return { ok: false };
  const [, startStr, endStr] = m;
  if (startStr === "" && endStr === "") return { ok: false };

  if (startStr === "") {
    const suffixLen = Number(endStr);
    if (!Number.isSafeInteger(suffixLen) || suffixLen <= 0) return { ok: false };
    const start = suffixLen >= totalLength ? 0 : totalLength - suffixLen;
    return { ok: true, start, end: totalLength - 1 };
  }

  const start = Number(startStr);
  if (!Number.isSafeInteger(start) || start < 0 || start >= totalLength) {
    return { ok: false };
  }
  if (endStr === "") {
    return { ok: true, start, end: totalLength - 1 };
  }
  const endRaw = Number(endStr);
  if (!Number.isSafeInteger(endRaw) || start > endRaw) {
    return { ok: false };
  }
  return { ok: true, start, end: Math.min(endRaw, totalLength - 1) };
}

function ifRangeMatches(ifRangeHeader: string | undefined, quotedEtag: string, rawToken?: string): boolean {
  if (ifRangeHeader === undefined) return true;
  const trimmed = ifRangeHeader.trim();
  if (!trimmed) return true;
  if (trimmed.startsWith("W/") || trimmed.startsWith("w/")) return false;
  const candidate = trimmed.length >= 2 && trimmed.startsWith('"') && trimmed.endsWith('"')
    ? trimmed.slice(1, -1)
    : trimmed;
  const target = stripETagDecoration(quotedEtag);
  return candidate === target || (rawToken !== undefined && candidate === rawToken);
}

function computeJsonETag(jsonBody: string): string {
  const digest = crypto.createHash("sha256").update(jsonBody, "utf8").digest("hex").slice(0, 32);
  return `"${digest}"`;
}

function stripETagDecoration(raw: string): string {
  let token = raw.trim();
  if (token.startsWith("W/") || token.startsWith("w/")) {
    token = token.slice(2).trim();
  }
  if (token.length >= 2 && token.startsWith('"') && token.endsWith('"')) {
    return token.slice(1, -1);
  }
  return token;
}

function ifNoneMatchMatches(ifNoneMatchHeader: string | undefined, etag: string): boolean {
  if (!ifNoneMatchHeader) return false;
  const trimmed = ifNoneMatchHeader.trim();
  if (!trimmed) return false;
  if (trimmed === "*") return true;
  const targetCore = stripETagDecoration(etag);
  for (const part of trimmed.split(",")) {
    const candidate = part.trim();
    if (!candidate) continue;
    if (candidate === "*") return true;
    if (stripETagDecoration(candidate) === targetCore) {
      return true;
    }
  }
  return false;
}

function respondJsonWithETag(c: Context, payload: unknown): Response {
  const jsonBody = JSON.stringify(payload);
  const etag = computeJsonETag(jsonBody);
  c.header("ETag", etag);
  if (ifNoneMatchMatches(c.req.header("If-None-Match"), etag)) {
    return c.body(null, 304);
  }
  return c.body(jsonBody, 200, {
    "Content-Type": "application/json; charset=UTF-8",
  });
}

export function serializeArenaRoom(r: ArenaRoomRecord) {
  return {
    code: r.code,
    name: r.name,
    host_id: r.hostId,
    host_name: r.hostName,
    status: r.status,
    revision: r.revision,
    chart_id: r.chartId,
    chart_title: r.chartTitle,
    difficulty: r.difficulty,
    difficulty_level: r.difficultyLevel,
    chart_hash: r.chartHash,
    market_chart_id: r.marketChartId,
    package_size: r.packageSize,
    started_at: r.startedAt,
    updated_at: r.updatedAt,
    players: r.players.map((p) => ({
      user_id: p.userId,
      username: p.username,
      dan_badge: p.danBadge,
      is_host: p.isHost,
      ready: p.ready,
      finished: p.finished,
      connected: p.connected,
      last_seen_at: p.lastSeenAt,
      score: p.score,
      accuracy: p.accuracy,
      combo: p.combo,
      max_combo: p.maxCombo,
      grade: p.grade,
      placement: p.placement,
    })),
    messages: r.messages.map((m) => ({
      id: m.id,
      user_id: m.userId,
      username: m.username,
      phrase_id: m.phraseId,
      text: m.text,
      sent_at: m.sentAt,
    })),
  };
}

function arenaErrorStatus(msg: string): 403 | 404 | 409 | 422 | 429 {
  const lower = msg.toLowerCase();
  if (lower.includes("not found")) return 404;
  if (lower.includes("only the room host") || lower.includes("not joined")) return 403;
  if (lower.includes("room is full") || lower.includes("already playing")) return 409;
  if (lower.includes("cooldown") || lower.includes("rate limit")) return 429;
  return 422;
}

export interface AppOptions {
  storage: IStorageAdapter;
  jwtSecret: string;
  serverVersion?: string;
  nowProvider?: () => number;
  wsHub?: ArenaWsHub;
}

function extractBearer(authHeader?: string): string | null {
  if (!authHeader) return null;
  const m = /^Bearer\s+(.+)$/i.exec(authHeader.trim());
  return m ? m[1].trim() : null;
}

function parseScoreSubmission(body: Record<string, unknown>): ScoreSubmission {
  const str = (a: string, b: string, def = ""): string => {
    const v = body[a] ?? body[b];
    return typeof v === "string" ? v : def;
  };
  const num = (a: string, b: string, def = 0): number => {
    const v = body[a] ?? body[b];
    return typeof v === "number" ? v : Number(v ?? def);
  };
  const bool = (a: string, b: string, def = false): boolean => {
    const v = body[a] ?? body[b];
    if (typeof v === "boolean") return v;
    if (typeof v === "number") return v !== 0;
    return def;
  };

  const replayRaw = body.replay_data ?? body.replayData;
  let replayData: string | undefined;
  if (typeof replayRaw === "string" && replayRaw.length > 0) {
    replayData = replayRaw;
  } else if (replayRaw && typeof replayRaw === "object") {
    replayData = JSON.stringify(replayRaw);
  }

  return {
    chartId: str("chart_id", "chartId"),
    chartTitle: str("chart_title", "chartTitle"),
    chartHash: str("chart_hash", "chartHash"),
    difficulty: str("difficulty", "difficulty"),
    difficultyLevel: num("difficulty_level", "difficultyLevel", 1.0),
    score: Math.trunc(num("score", "score", -1)),
    accuracy: num("accuracy", "accuracy", -1),
    maxCombo: Math.trunc(num("max_combo", "maxCombo", 0)),
    grade: str("grade", "grade", "D"),
    perfectCount: Math.trunc(num("perfect_count", "perfectCount", -1)),
    greatCount: Math.trunc(num("great_count", "greatCount", 0)),
    goodCount: Math.trunc(num("good_count", "goodCount", 0)),
    badCount: Math.trunc(num("bad_count", "badCount", 0)),
    missCount: Math.trunc(num("miss_count", "missCount", 0)),
    totalJudgments: Math.trunc(num("total_judgments", "totalJudgments", 0)),
    synergyCount: Math.trunc(num("synergy_count", "synergyCount", 0)),
    isFullCombo: bool("is_full_combo", "isFullCombo", false),
    isAllPerfect: bool("is_all_perfect", "isAllPerfect", false),
    assisted: bool("assisted", "assisted", false),
    playbackRate: num("playback_rate", "playbackRate", 1.0),
    replayData,
  };
}

export function createApp(opts: AppOptions): Hono {
  const app = new Hono();
  const { storage, jwtSecret } = opts;
  const serverVersion = opts.serverVersion || process.env.SAKURA_LATEST_VERSION || "v4.6.0";

  app.use("*", cors());

  const resolveAuth = (authHeader?: string): JwtPayload | null => {
    const token = extractBearer(authHeader);
    if (!token) return null;
    const payload = verifyJwt(token, jwtSecret);
    if (!payload) return null;
    const user = storage.findUserById(payload.sub);
    if (!user) return null;
    return payload;
  };

  app.get("/api/v1/health", (c) => {
    return c.json({
      ok: true,
      service: "sakura-online-server",
      mode: storage.mode,
      version: serverVersion,
      timestamp: Math.floor(Date.now() / 1000),
    });
  });

  app.get("/api/v1/version", (c) => {
    const tag = process.env.SAKURA_LATEST_VERSION || serverVersion;
    const normalizedTag = tag.startsWith("v") ? tag : `v${tag}`;
    const baseDownloadUrl = `https://github.com/StevenLee147/Sakura/releases/download/${normalizedTag}`;
    const installerAssetName = `Sakura-${normalizedTag}-win64-setup.exe`;
    const portableAssetName = `Sakura-${normalizedTag}-win64.zip`;
    const sha256AssetName = `Sakura-${normalizedTag}-SHA256SUMS.txt`;
    const installerExeUrl = `${baseDownloadUrl}/${installerAssetName}`;
    const portableZipUrl = `${baseDownloadUrl}/${portableAssetName}`;
    const sha256SumsUrl = `${baseDownloadUrl}/${sha256AssetName}`;
    return c.json({
      tag_name: normalizedTag,
      latest_version: normalizedTag,
      name: `Sakura-樱 ${normalizedTag}`,
      html_url: `https://github.com/StevenLee147/Sakura/releases/tag/${normalizedTag}`,
      download_url: installerExeUrl,
      portable_zip_url: portableZipUrl,
      installer_exe_url: installerExeUrl,
      sha256_sums_url: sha256SumsUrl,
      assets: [
        {
          name: installerAssetName,
          browser_download_url: installerExeUrl,
        },
        {
          name: portableAssetName,
          browser_download_url: portableZipUrl,
        },
        {
          name: sha256AssetName,
          browser_download_url: sha256SumsUrl,
        },
      ],
      body: "Sakura-樱 Online Ecosystem Update: Global Leaderboards, Replay Sharing, Sakura Rating & Auto-Updater.",
      published_at: new Date().toISOString(),
    });
  });

  const serializeAuthUser = (user: UserRecord) => ({
    id: user.id,
    username: user.username,
    is_guest: user.isGuest,
    total_pp: storage.getUserTotalPP(user.id),
    sakura_rating: storage.getUserSakuraRating(user.id),
    dan_badge: user.danBadge,
  });

  const resolveNowSec = (): number =>
    opts.nowProvider ? Math.floor(opts.nowProvider() / 1000) : Math.floor(Date.now() / 1000);

  const issueSessionTokens = (user: UserRecord, deviceName = "") => {
    const nowSec = resolveNowSec();
    const { token, expiresAt } = signJwtWithExpiry(
      { sub: user.id, username: user.username, guest: user.isGuest },
      jwtSecret
    );
    const refreshToken = generateRefreshToken();
    const refreshExpiresAt = nowSec + REFRESH_TOKEN_TTL_SEC;
    storage.createAuthSession(user.id, hashRefreshToken(refreshToken), refreshExpiresAt, deviceName, nowSec);
    return {
      token,
      refresh_token: refreshToken,
      expires_at: expiresAt,
      user: serializeAuthUser(user),
    };
  };

  const extractDeviceName = (body: Record<string, unknown>): string => {
    const raw = body.device_name ?? body.deviceName;
    return typeof raw === "string" ? raw : "";
  };

  app.post("/api/v1/auth/guest", async (c) => {
    let body: Record<string, unknown> = {};
    try {
      body = (await c.req.json()) as Record<string, unknown>;
    } catch {
      body = {};
    }
    const nickname = typeof body.nickname === "string" ? body.nickname : undefined;
    const user = storage.createGuestUser(nickname);
    return c.json({
      ok: true,
      ...issueSessionTokens(user, extractDeviceName(body)),
    }, 201);
  });

  app.post("/api/v1/auth/register", async (c) => {
    let body: Record<string, unknown>;
    try {
      body = (await c.req.json()) as Record<string, unknown>;
    } catch {
      return c.json({ ok: false, error: "Invalid JSON body." }, 400);
    }
    const username = typeof body.username === "string" ? body.username.trim() : "";
    const password = typeof body.password === "string" ? body.password : "";
    if (!/^[A-Za-z0-9_\u4e00-\u9fa5-]{2,24}$/.test(username)) {
      return c.json({ ok: false, error: "Username must be 2-24 characters (letters, digits, _, -, or CJK)." }, 400);
    }
    if (password.length < 6 || password.length > 128) {
      return c.json({ ok: false, error: "Password must be between 6 and 128 characters." }, 400);
    }
    if (storage.findUserByUsername(username)) {
      return c.json({ ok: false, error: "Username already exists." }, 409);
    }
    const user = storage.registerUser(username, hashPassword(password));
    return c.json({
      ok: true,
      ...issueSessionTokens(user, extractDeviceName(body)),
    }, 201);
  });

  app.post("/api/v1/auth/login", async (c) => {
    let body: Record<string, unknown>;
    try {
      body = (await c.req.json()) as Record<string, unknown>;
    } catch {
      return c.json({ ok: false, error: "Invalid JSON body." }, 400);
    }
    const username = typeof body.username === "string" ? body.username.trim() : "";
    const password = typeof body.password === "string" ? body.password : "";
    const user = storage.findUserByUsername(username);
    if (!user || user.isGuest || !verifyPassword(password, user.passwordHash)) {
      return c.json({ ok: false, error: "Invalid username or password." }, 401);
    }
    return c.json({
      ok: true,
      ...issueSessionTokens(user, extractDeviceName(body)),
    });
  });

  app.post("/api/v1/auth/refresh", async (c) => {
    let body: Record<string, unknown>;
    try {
      body = (await c.req.json()) as Record<string, unknown>;
    } catch {
      return c.json({ ok: false, error: "Invalid JSON body." }, 400);
    }
    const rawRefresh = body.refresh_token ?? body.refreshToken;
    const oldRefreshToken = typeof rawRefresh === "string" ? rawRefresh.trim() : "";
    if (!oldRefreshToken) {
      return c.json({ ok: false, code: "session_expired", error: "Missing refresh token." }, 401);
    }
    const rawDevice = body.device_name ?? body.deviceName;
    const deviceName = typeof rawDevice === "string" ? rawDevice : undefined;

    const nowSec = resolveNowSec();
    const newRefreshToken = generateRefreshToken();
    const newRefreshExpiresAt = nowSec + REFRESH_TOKEN_TTL_SEC;
    const user = storage.rotateAuthSession(
      hashRefreshToken(oldRefreshToken),
      hashRefreshToken(newRefreshToken),
      newRefreshExpiresAt,
      deviceName,
      nowSec
    );
    if (!user) {
      return c.json(
        { ok: false, code: "session_expired", error: "Refresh token is invalid, expired, or revoked." },
        401
      );
    }
    const { token, expiresAt } = signJwtWithExpiry(
      { sub: user.id, username: user.username, guest: user.isGuest },
      jwtSecret
    );
    return c.json({
      ok: true,
      token,
      refresh_token: newRefreshToken,
      expires_at: expiresAt,
      user: serializeAuthUser(user),
    });
  });

  app.post("/api/v1/auth/logout", async (c) => {
    let body: Record<string, unknown> = {};
    try {
      const parsed = await c.req.json();
      if (parsed && typeof parsed === "object" && !Array.isArray(parsed)) {
        body = parsed as Record<string, unknown>;
      }
    } catch {
      body = {};
    }
    const rawRefresh = body.refresh_token ?? body.refreshToken;
    const refreshToken = typeof rawRefresh === "string" ? rawRefresh.trim() : "";
    const nowSec = resolveNowSec();
    const auth = resolveAuth(c.req.header("Authorization"));
    if (refreshToken) {
      storage.revokeAuthSession(hashRefreshToken(refreshToken), nowSec);
    } else if (auth) {
      storage.revokeUserAuthSessions(auth.sub, undefined, nowSec);
    }
    return c.json({ ok: true });
  });

  app.post("/api/v1/auth/upgrade-guest", async (c) => {
    const auth = resolveAuth(c.req.header("Authorization"));
    if (!auth) {
      return c.json({ ok: false, error: "Unauthorized." }, 401);
    }
    const currentUser = storage.findUserById(auth.sub);
    if (!currentUser) {
      return c.json({ ok: false, error: "User not found." }, 401);
    }
    if (!currentUser.isGuest) {
      return c.json({ ok: false, error: "Account is already a registered user." }, 400);
    }
    let body: Record<string, unknown>;
    try {
      body = (await c.req.json()) as Record<string, unknown>;
    } catch {
      return c.json({ ok: false, error: "Invalid JSON body." }, 400);
    }
    const username = typeof body.username === "string" ? body.username.trim() : "";
    const password = typeof body.password === "string" ? body.password : "";
    if (!/^[A-Za-z0-9_\u4e00-\u9fa5-]{2,24}$/.test(username)) {
      return c.json({ ok: false, error: "Username must be 2-24 characters (letters, digits, _, -, or CJK)." }, 400);
    }
    if (password.length < 6 || password.length > 128) {
      return c.json({ ok: false, error: "Password must be between 6 and 128 characters." }, 400);
    }
    const existing = storage.findUserByUsername(username);
    if (existing && existing.id !== currentUser.id) {
      return c.json({ ok: false, error: "Username already exists." }, 409);
    }
    try {
      const updatedUser = storage.upgradeGuestUser(currentUser.id, username, hashPassword(password));
      const nowSec = resolveNowSec();
      const rawOldRefresh = body.refresh_token ?? body.refreshToken;
      if (typeof rawOldRefresh === "string" && rawOldRefresh.trim().length > 0) {
        storage.revokeAuthSession(hashRefreshToken(rawOldRefresh.trim()), nowSec);
      }
      storage.revokeUserAuthSessions(currentUser.id, undefined, nowSec);
      return c.json({
        ok: true,
        ...issueSessionTokens(updatedUser, extractDeviceName(body)),
      });
    } catch (err) {
      const msg = err instanceof Error ? err.message : "Failed to upgrade guest account.";
      if (msg.toLowerCase().includes("already exists")) {
        return c.json({ ok: false, error: msg }, 409);
      }
      return c.json({ ok: false, error: msg }, 400);
    }
  });

  app.post("/api/v1/auth/change-password", async (c) => {
    const auth = resolveAuth(c.req.header("Authorization"));
    if (!auth) {
      return c.json({ ok: false, error: "Unauthorized." }, 401);
    }
    const user = storage.findUserById(auth.sub);
    if (!user) {
      return c.json({ ok: false, error: "User not found." }, 401);
    }
    if (user.isGuest) {
      return c.json({ ok: false, error: "Guest accounts cannot change password." }, 400);
    }
    let body: Record<string, unknown>;
    try {
      body = (await c.req.json()) as Record<string, unknown>;
    } catch {
      return c.json({ ok: false, error: "Invalid JSON body." }, 400);
    }
    const rawOld = body.old_password ?? body.oldPassword;
    const rawNew = body.new_password ?? body.newPassword;
    const oldPassword = typeof rawOld === "string" ? rawOld : "";
    const newPassword = typeof rawNew === "string" ? rawNew : "";
    if (!oldPassword || !verifyPassword(oldPassword, user.passwordHash)) {
      return c.json({ ok: false, error: "Incorrect current password." }, 401);
    }
    if (newPassword.length < 6 || newPassword.length > 128) {
      return c.json({ ok: false, error: "New password must be between 6 and 128 characters." }, 400);
    }
    const nowSec = resolveNowSec();
    storage.updateUserPassword(user.id, hashPassword(newPassword));
    storage.revokeUserAuthSessions(user.id, undefined, nowSec);
    const refreshedUser = storage.findUserById(user.id)!;
    return c.json({
      ok: true,
      ...issueSessionTokens(refreshedUser, extractDeviceName(body)),
    });
  });

  app.get("/api/v1/auth/me", (c) => {
    const auth = resolveAuth(c.req.header("Authorization"));
    if (!auth) {
      return c.json({ ok: false, error: "Unauthorized." }, 401);
    }
    const user = storage.findUserById(auth.sub);
    if (!user) {
      return c.json({ ok: false, error: "User not found." }, 401);
    }
    return c.json({
      ok: true,
      user: {
        id: user.id,
        username: user.username,
        is_guest: user.isGuest,
        total_pp: storage.getUserTotalPP(user.id),
        sakura_rating: storage.getUserSakuraRating(user.id),
        dan_badge: user.danBadge,
      },
    });
  });

  app.post("/api/v1/scores", async (c) => {
    const auth = resolveAuth(c.req.header("Authorization"));
    if (!auth) {
      return c.json({ ok: false, error: "Unauthorized." }, 401);
    }
    let body: Record<string, unknown>;
    try {
      body = (await c.req.json()) as Record<string, unknown>;
    } catch {
      return c.json({ ok: false, error: "Invalid JSON body." }, 400);
    }
    try {
      const sub = parseScoreSubmission(body);
      const res = storage.submitScore(auth.sub, sub);
      const totalPp = storage.getUserTotalPP(auth.sub);
      const sakuraRating = storage.getUserSakuraRating(auth.sub);
      return c.json({
        ok: true,
        score_id: res.scoreId,
        pp: res.pp,
        rank: res.rank,
        new_best: res.newBest,
        total_pp: totalPp,
        sakura_rating: sakuraRating,
      }, 201);
    } catch (err) {
      const msg = err instanceof Error ? err.message : "Score validation failed.";
      return c.json({ ok: false, error: msg }, 422);
    }
  });

  app.get("/api/v1/leaderboards/:chartId", (c) => {
    const chartId = c.req.param("chartId");
    const difficulty = c.req.query("difficulty") || "Normal";
    const scopeRaw = (c.req.query("scope") || "global").toLowerCase();
    const scope: "global" | "rivals" = scopeRaw === "rivals" ? "rivals" : "global";
    const limit = Number(c.req.query("limit") || "50");
    const auth = resolveAuth(c.req.header("Authorization"));
    if (scope === "rivals" && !auth) {
      return c.json({ ok: false, error: "Unauthorized." }, 401);
    }
    const lb = storage.getLeaderboard(chartId, difficulty, Number.isFinite(limit) ? limit : 50, auth?.sub, scope);
    return respondJsonWithETag(c, {
      ok: true,
      chart_id: chartId,
      difficulty,
      scope,
      my_rank: lb.myRank,
      entries: lb.entries.map(serializeLeaderboardEntry),
    });
  });

  app.get("/api/v1/daily", (c) => {
    try {
      const spec = computeDailyChallenge(c.req.query("date"));
      const limit = Number(c.req.query("limit") || "20");
      const auth = resolveAuth(c.req.header("Authorization"));
      const lb = storage.getDailyLeaderboard(spec.date, Number.isFinite(limit) ? limit : 20, auth?.sub);
      return respondJsonWithETag(c, {
        ok: true,
        daily: {
          date: spec.date,
          chart_id: spec.chartId,
          chart_title: spec.chartTitle,
          difficulty: spec.difficulty,
          difficulty_level: spec.difficultyLevel,
          goal_text: spec.goalText,
          target_score: spec.targetScore,
        },
        my_rank: lb.myRank,
        entries: lb.entries.map(serializeLeaderboardEntry),
      });
    } catch (err) {
      const msg = err instanceof Error ? err.message : "Invalid daily challenge query.";
      return c.json({ ok: false, error: msg }, 400);
    }
  });

  app.post("/api/v1/daily/scores", async (c) => {
    const auth = resolveAuth(c.req.header("Authorization"));
    if (!auth) {
      return c.json({ ok: false, error: "Unauthorized." }, 401);
    }
    let body: Record<string, unknown>;
    try {
      body = (await c.req.json()) as Record<string, unknown>;
    } catch {
      return c.json({ ok: false, error: "Invalid JSON body." }, 400);
    }
    try {
      const rawDate = body.date ?? body.date_utc8 ?? body.dateUtc8 ?? c.req.query("date");
      const dateStr = typeof rawDate === "string" ? rawDate : undefined;
      const sub = parseScoreSubmission(body);
      const res = storage.submitDailyScore(auth.sub, sub, dateStr);
      return c.json({
        ok: true,
        date: res.date,
        rank: res.rank,
        new_best: res.newBest,
        sakura_rating: storage.getUserSakuraRating(auth.sub),
      }, 201);
    } catch (err) {
      const msg = err instanceof Error ? err.message : "Daily score validation failed.";
      return c.json({ ok: false, error: msg }, 422);
    }
  });

  app.get("/api/v1/daily/leaderboard", (c) => {
    try {
      const spec = computeDailyChallenge(c.req.query("date"));
      const limit = Number(c.req.query("limit") || "50");
      const auth = resolveAuth(c.req.header("Authorization"));
      const lb = storage.getDailyLeaderboard(spec.date, Number.isFinite(limit) ? limit : 50, auth?.sub);
      return respondJsonWithETag(c, {
        ok: true,
        date: spec.date,
        my_rank: lb.myRank,
        entries: lb.entries.map(serializeLeaderboardEntry),
      });
    } catch (err) {
      const msg = err instanceof Error ? err.message : "Invalid daily leaderboard query.";
      return c.json({ ok: false, error: msg }, 400);
    }
  });

  app.get("/api/v1/replays/:scoreId", (c) => {
    const scoreId = c.req.param("scoreId");
    const data = storage.getReplayData(scoreId);
    if (!data) {
      return c.json({ ok: false, error: "Replay not found." }, 404);
    }
    return c.body(data, 200, {
      "Content-Type": "application/json; charset=utf-8",
    });
  });

  app.post("/api/v1/charts", async (c) => {
    const auth = resolveAuth(c.req.header("Authorization"));
    if (!auth) return c.json({ ok: false, error: "Unauthorized." }, 401);
    const user = storage.findUserById(auth.sub);
    if (!user) return c.json({ ok: false, error: "User not found." }, 401);

    try {
      const ct = (c.req.header("Content-Type") || "").toLowerCase();
      let pkgBuffer: Buffer;
      let description = c.req.query("description") || "";
      if (ct.includes("application/json")) {
        const body = (await c.req.json()) as Record<string, unknown>;
        const b64 = typeof body.data_base64 === "string" ? body.data_base64 : "";
        if (!b64) return c.json({ ok: false, error: "Missing data_base64 in JSON body." }, 400);
        if (typeof body.description === "string") description = body.description;
        pkgBuffer = Buffer.from(b64, "base64");
      } else {
        const ab = await c.req.arrayBuffer();
        pkgBuffer = Buffer.from(ab);
      }
      if (pkgBuffer.length === 0) {
        return c.json({ ok: false, error: "Empty .sakura package body." }, 400);
      }
      const item = storage.publishChart(user.id, user.username, pkgBuffer, description);
      return c.json({ ok: true, chart: serializeMarketChart(item) }, 201);
    } catch (err) {
      const msg = err instanceof Error ? err.message : "Chart validation failed.";
      return c.json({ ok: false, error: msg }, 422);
    }
  });

  app.get("/api/v1/charts", (c) => {
    const auth = resolveAuth(c.req.header("Authorization"));
    const q = c.req.query("q") || "";
    const tag = c.req.query("tag") || "";
    const sortRaw = c.req.query("sort") || "newest";
    const sort = sortRaw === "popular" || sortRaw === "rating" ? sortRaw : "newest";
    const minRaw = c.req.query("minLevel");
    const maxRaw = c.req.query("maxLevel");
    const page = Number(c.req.query("page") || "1");
    const pageSize = Number(c.req.query("pageSize") || "20");
    const res = storage.listCharts({
      q,
      tag,
      sort,
      minLevel: minRaw !== undefined && minRaw !== "" ? Number(minRaw) : undefined,
      maxLevel: maxRaw !== undefined && maxRaw !== "" ? Number(maxRaw) : undefined,
      page: Number.isFinite(page) ? page : 1,
      pageSize: Number.isFinite(pageSize) ? pageSize : 20,
      currentUserId: auth?.sub,
    });
    return respondJsonWithETag(c, {
      ok: true,
      total: res.total,
      page: res.page,
      page_size: res.pageSize,
      charts: res.charts.map(serializeMarketChart),
    });
  });

  app.get("/api/v1/charts/:id", (c) => {
    const auth = resolveAuth(c.req.header("Authorization"));
    const detail = storage.getChartById(c.req.param("id"), auth?.sub);
    if (!detail) return c.json({ ok: false, error: "Chart not found." }, 404);
    return c.json({
      ok: true,
      chart: serializeMarketChart(detail.chart),
      ratings: detail.ratings.map((r) => ({
        user_id: r.userId,
        username: r.username,
        rating: r.rating,
        comment: r.comment,
        updated_at: r.updatedAt,
      })),
    });
  });

  const handleMarketChartCover = (c: Context) => {
    const media = storage.getMarketChartMedia(c.req.param("id") || "", "cover");
    if (!media) {
      return c.json({ ok: false, error: "Chart cover not found." }, 404);
    }
    if (ifNoneMatchMatches(c.req.header("If-None-Match"), media.etag)) {
      return new Response(null, {
        status: 304,
        headers: {
          ETag: media.etag,
          "Cache-Control": MARKET_MEDIA_CACHE_CONTROL,
        },
      });
    }
    const isHead = c.req.method.toUpperCase() === "HEAD";
    return new Response(isHead ? null : new Uint8Array(media.buffer), {
      status: 200,
      headers: {
        "Content-Type": media.mimeType,
        "Content-Length": String(media.buffer.length),
        ETag: media.etag,
        "Cache-Control": MARKET_MEDIA_CACHE_CONTROL,
      },
    });
  };

  const handleMarketChartPreview = (c: Context) => {
    const media = storage.getMarketChartMedia(c.req.param("id") || "", "preview");
    if (!media) {
      return c.json({ ok: false, error: "Chart audio preview not found." }, 404);
    }
    if (ifNoneMatchMatches(c.req.header("If-None-Match"), media.etag)) {
      return new Response(null, {
        status: 304,
        headers: {
          ETag: media.etag,
          "Accept-Ranges": "bytes",
          "Cache-Control": MARKET_MEDIA_CACHE_CONTROL,
        },
      });
    }
    const total = media.buffer.length;
    const isHead = c.req.method.toUpperCase() === "HEAD";
    if (isHead) {
      return new Response(null, {
        status: 200,
        headers: {
          "Content-Type": media.mimeType,
          "Content-Length": String(total),
          ETag: media.etag,
          "Accept-Ranges": "bytes",
          "Cache-Control": MARKET_MEDIA_CACHE_CONTROL,
        },
      });
    }
    const rangeHeader = c.req.header("Range");
    const ifRangeHeader = c.req.header("If-Range");
    if (rangeHeader !== undefined && ifRangeMatches(ifRangeHeader, media.etag)) {
      const parsed = parseHttpByteRange(rangeHeader, total);
      if (!parsed.ok) {
        return new Response(null, {
          status: 416,
          headers: {
            "Content-Type": media.mimeType,
            ETag: media.etag,
            "Accept-Ranges": "bytes",
            "Content-Range": `bytes */${total}`,
            "Cache-Control": MARKET_MEDIA_CACHE_CONTROL,
          },
        });
      }
      const slice = media.buffer.subarray(parsed.start, parsed.end + 1);
      return new Response(new Uint8Array(slice), {
        status: 206,
        headers: {
          "Content-Type": media.mimeType,
          "Content-Length": String(slice.length),
          "Content-Range": `bytes ${parsed.start}-${parsed.end}/${total}`,
          ETag: media.etag,
          "Accept-Ranges": "bytes",
          "Cache-Control": MARKET_MEDIA_CACHE_CONTROL,
        },
      });
    }
    return new Response(new Uint8Array(media.buffer), {
      status: 200,
      headers: {
        "Content-Type": media.mimeType,
        "Content-Length": String(total),
        ETag: media.etag,
        "Accept-Ranges": "bytes",
        "Cache-Control": MARKET_MEDIA_CACHE_CONTROL,
      },
    });
  };

  const handleMarketChartDownload = (c: Context) => {
    const dl = storage.downloadChartPackage(c.req.param("id") || "", { incrementDownloads: false });
    if (!dl) {
      return c.json({ ok: false, error: "Chart package not found." }, 404);
    }
    const total = dl.buffer.length;
    const pkgSha = dl.chart.packageSha256;
    const pkgEtag = `"${pkgSha}"`;
    const baseHeaders: Record<string, string> = {
      "Accept-Ranges": "bytes",
      ETag: pkgEtag,
      "X-Sakura-Sha256": pkgSha,
      "Content-Type": "application/octet-stream",
      "Content-Disposition": `attachment; filename="${dl.chart.id}.sakura"`,
    };
    if (c.req.method.toUpperCase() === "HEAD") {
      return new Response(null, {
        status: 200,
        headers: {
          ...baseHeaders,
          "Content-Length": String(total),
        },
      });
    }

    const rangeHeader = c.req.header("Range");
    const ifRangeHeader = c.req.header("If-Range");
    if (rangeHeader === undefined || !ifRangeMatches(ifRangeHeader, pkgEtag, pkgSha)) {
      storage.incrementChartDownloads(dl.chart.id);
      return new Response(new Uint8Array(dl.buffer), {
        status: 200,
        headers: {
          ...baseHeaders,
          "Content-Length": String(total),
        },
      });
    }

    const parsed = parseHttpByteRange(rangeHeader, total);
    if (!parsed.ok) {
      return new Response(null, {
        status: 416,
        headers: {
          ...baseHeaders,
          "Content-Range": `bytes */${total}`,
        },
      });
    }
    if (parsed.start === 0) {
      storage.incrementChartDownloads(dl.chart.id);
    }
    const slice = dl.buffer.subarray(parsed.start, parsed.end + 1);
    return new Response(new Uint8Array(slice), {
      status: 206,
      headers: {
        ...baseHeaders,
        "Content-Range": `bytes ${parsed.start}-${parsed.end}/${total}`,
        "Content-Length": String(slice.length),
      },
    });
  };

  app.on(["GET", "HEAD"], "/api/v1/market/charts/:id/cover", handleMarketChartCover);
  app.on(["GET", "HEAD"], "/api/v1/charts/:id/cover", handleMarketChartCover);
  app.on(["GET", "HEAD"], "/api/v1/market/charts/:id/preview", handleMarketChartPreview);
  app.on(["GET", "HEAD"], "/api/v1/charts/:id/preview", handleMarketChartPreview);
  app.on(["GET", "HEAD"], "/api/v1/market/charts/:id/download", handleMarketChartDownload);
  app.on(["GET", "HEAD"], "/api/v1/charts/:id/download", handleMarketChartDownload);

  app.post("/api/v1/charts/:id/rate", async (c) => {
    const auth = resolveAuth(c.req.header("Authorization"));
    if (!auth) return c.json({ ok: false, error: "Unauthorized." }, 401);
    const user = storage.findUserById(auth.sub);
    if (!user) return c.json({ ok: false, error: "User not found." }, 401);
    let body: Record<string, unknown>;
    try {
      body = (await c.req.json()) as Record<string, unknown>;
    } catch {
      return c.json({ ok: false, error: "Invalid JSON body." }, 400);
    }
    try {
      const rating = Number(body.rating);
      const comment = typeof body.comment === "string" ? body.comment : "";
      const res = storage.rateChart(c.req.param("id"), user.id, user.username, rating, comment);
      return c.json({
        ok: true,
        rating_avg: res.ratingAvg,
        rating_count: res.ratingCount,
        my_rating: res.myRating,
      });
    } catch (err) {
      const msg = err instanceof Error ? err.message : "Failed to rate chart.";
      return c.json({ ok: false, error: msg }, msg.includes("not found") ? 404 : 422);
    }
  });

  app.post("/api/v1/sync/push", async (c) => {
    const auth = resolveAuth(c.req.header("Authorization"));
    if (!auth) return c.json({ ok: false, error: "Unauthorized." }, 401);
    let body: Record<string, unknown>;
    try {
      body = (await c.req.json()) as Record<string, unknown>;
    } catch {
      return c.json({ ok: false, error: "Invalid JSON body." }, 400);
    }
    const rawScores = Array.isArray(body.scores) ? body.scores : [];
    const scores: CloudScoreRecord[] = rawScores.map((raw) => {
      const r = (raw || {}) as Record<string, unknown>;
      return {
        chartId: String(r.chart_id ?? r.chartId ?? ""),
        chartTitle: String(r.chart_title ?? r.chartTitle ?? ""),
        chartHash: String(r.chart_hash ?? r.chartHash ?? ""),
        difficulty: String(r.difficulty ?? "Normal"),
        difficultyLevel: Number(r.difficulty_level ?? r.difficultyLevel ?? 1),
        score: Math.trunc(Number(r.score ?? 0)),
        accuracy: Number(r.accuracy ?? 0),
        maxCombo: Math.trunc(Number(r.max_combo ?? r.maxCombo ?? 0)),
        grade: String(r.grade ?? "D"),
        perfectCount: Math.trunc(Number(r.perfect_count ?? r.perfectCount ?? 0)),
        greatCount: Math.trunc(Number(r.great_count ?? r.greatCount ?? 0)),
        goodCount: Math.trunc(Number(r.good_count ?? r.goodCount ?? 0)),
        badCount: Math.trunc(Number(r.bad_count ?? r.badCount ?? 0)),
        missCount: Math.trunc(Number(r.miss_count ?? r.missCount ?? 0)),
        isFullCombo: Boolean(r.is_full_combo ?? r.isFullCombo ?? false),
        isAllPerfect: Boolean(r.is_all_perfect ?? r.isAllPerfect ?? false),
        playedAt: Math.trunc(Number(r.played_at ?? r.playedAt ?? 0)),
      };
    });
    const rawAchs = Array.isArray(body.achievements) ? body.achievements : [];
    const achievements: CloudAchievementRecord[] = rawAchs.map((raw) => {
      const a = (raw || {}) as Record<string, unknown>;
      return {
        id: String(a.id ?? ""),
        unlockedAt: Math.trunc(Number(a.unlocked_at ?? a.unlockedAt ?? 0)),
      };
    });
    const rawCoursesInput = body.course_records ?? body.courseRecords;
    const rawCourses = Array.isArray(rawCoursesInput) ? rawCoursesInput : [];
    const courseRecords: CloudCourseRecord[] = rawCourses.map((raw) => {
      const cr = (raw || {}) as Record<string, unknown>;
      return {
        courseId: String(cr.course_id ?? cr.courseId ?? ""),
        badgeText: String(cr.badge_text ?? cr.badgeText ?? ""),
        danRank: Math.trunc(Number(cr.dan_rank ?? cr.danRank ?? 0)),
        totalScore: Math.trunc(Number(cr.total_score ?? cr.totalScore ?? 0)),
        avgAccuracy: Number(cr.avg_accuracy ?? cr.avgAccuracy ?? 0),
        remainingLife: Number(cr.remaining_life ?? cr.remainingLife ?? 0),
        cleared: Boolean(cr.cleared ?? false),
        clearedAt: Math.trunc(Number(cr.cleared_at ?? cr.clearedAt ?? 0)),
      };
    });
    const settings = body.settings && typeof body.settings === "object" && !Array.isArray(body.settings)
      ? (body.settings as Record<string, unknown>)
      : undefined;
    const settingsUpdatedAt = Number(body.settings_updated_at ?? body.settingsUpdatedAt ?? 0);

    const merged = storage.pushCloudSync(auth.sub, {
      scores,
      achievements,
      courseRecords,
      settings,
      settingsUpdatedAt,
    });
    return c.json({
      ok: true,
      synced_at: merged.snapshot.syncedAt,
      scores_merged: merged.scoresMerged,
      achievements_merged: merged.achievementsMerged,
      courses_merged: merged.coursesMerged,
      scores: merged.snapshot.scores.map((s) => ({
        chart_id: s.chartId,
        chart_title: s.chartTitle,
        chart_hash: s.chartHash,
        difficulty: s.difficulty,
        difficulty_level: s.difficultyLevel,
        score: s.score,
        accuracy: s.accuracy,
        max_combo: s.maxCombo,
        grade: s.grade,
        perfect_count: s.perfectCount,
        great_count: s.greatCount,
        good_count: s.goodCount,
        bad_count: s.badCount,
        miss_count: s.missCount,
        is_full_combo: s.isFullCombo,
        is_all_perfect: s.isAllPerfect,
        played_at: s.playedAt,
      })),
      achievements: merged.snapshot.achievements.map((a) => ({ id: a.id, unlocked_at: a.unlockedAt })),
      course_records: merged.snapshot.courseRecords.map((cr) => ({
        course_id: cr.courseId,
        badge_text: cr.badgeText,
        dan_rank: cr.danRank,
        total_score: cr.totalScore,
        avg_accuracy: cr.avgAccuracy,
        remaining_life: cr.remainingLife,
        cleared: cr.cleared,
        cleared_at: cr.clearedAt,
      })),
      settings: merged.snapshot.settings,
      settings_updated_at: merged.snapshot.settingsUpdatedAt,
    });
  });

  app.get("/api/v1/sync/pull", (c) => {
    const auth = resolveAuth(c.req.header("Authorization"));
    if (!auth) return c.json({ ok: false, error: "Unauthorized." }, 401);
    const snap = storage.pullCloudSync(auth.sub);
    return c.json({
      ok: true,
      synced_at: snap.syncedAt,
      scores: snap.scores.map((s) => ({
        chart_id: s.chartId,
        chart_title: s.chartTitle,
        chart_hash: s.chartHash,
        difficulty: s.difficulty,
        difficulty_level: s.difficultyLevel,
        score: s.score,
        accuracy: s.accuracy,
        max_combo: s.maxCombo,
        grade: s.grade,
        perfect_count: s.perfectCount,
        great_count: s.greatCount,
        good_count: s.goodCount,
        bad_count: s.badCount,
        miss_count: s.missCount,
        is_full_combo: s.isFullCombo,
        is_all_perfect: s.isAllPerfect,
        played_at: s.playedAt,
      })),
      achievements: snap.achievements.map((a) => ({ id: a.id, unlocked_at: a.unlockedAt })),
      course_records: snap.courseRecords.map((cr) => ({
        course_id: cr.courseId,
        badge_text: cr.badgeText,
        dan_rank: cr.danRank,
        total_score: cr.totalScore,
        avg_accuracy: cr.avgAccuracy,
        remaining_life: cr.remainingLife,
        cleared: cr.cleared,
        cleared_at: cr.clearedAt,
      })),
      settings: snap.settings,
      settings_updated_at: snap.settingsUpdatedAt,
    });
  });

  const resolveArenaNow = (c: Context): { nowSec?: number; nowMs?: number } => {
    const rawMs = c.req.query("now_ms") ?? c.req.header("X-Sakura-Now-Ms");
    const rawSec = c.req.query("now") ?? c.req.query("now_sec") ?? c.req.header("X-Sakura-Now");
    if (rawMs !== undefined && rawMs.trim() !== "") {
      const ms = Number(rawMs);
      if (Number.isFinite(ms) && ms > 0) {
        return { nowMs: Math.trunc(ms), nowSec: Math.floor(ms / 1000) };
      }
    }
    if (rawSec !== undefined && rawSec.trim() !== "") {
      const sec = Number(rawSec);
      if (Number.isFinite(sec) && sec > 0) {
        return { nowSec: Math.floor(sec), nowMs: Math.floor(sec * 1000) };
      }
    }
    if (opts.nowProvider) {
      const ms = opts.nowProvider();
      return { nowMs: Math.trunc(ms), nowSec: Math.floor(ms / 1000) };
    }
    return {};
  };

  app.post("/api/v1/rooms", async (c) => {
    const auth = resolveAuth(c.req.header("Authorization"));
    if (!auth) return c.json({ ok: false, error: "Unauthorized." }, 401);
    let body: Record<string, unknown>;
    try {
      body = (await c.req.json()) as Record<string, unknown>;
    } catch {
      return c.json({ ok: false, error: "Invalid JSON body." }, 400);
    }
    try {
      const { nowSec } = resolveArenaNow(c);
      const nameRaw = body.name ?? body.room_name ?? body.roomName;
      const chartIdRaw = body.chart_id ?? body.chartId;
      const chartTitleRaw = body.chart_title ?? body.chartTitle;
      const difficultyRaw = body.difficulty ?? body.difficulty_name ?? body.difficultyName;
      const diffLevelRaw = body.difficulty_level ?? body.difficultyLevel;
      const chartHashRaw = body.chart_hash ?? body.chartHash;
      const marketChartIdRaw = body.market_chart_id ?? body.marketChartId;

      const room = storage.createArenaRoom(
        auth.sub,
        {
          name: typeof nameRaw === "string" ? nameRaw : "",
          chartId: typeof chartIdRaw === "string" ? chartIdRaw : "",
          chartTitle: typeof chartTitleRaw === "string" ? chartTitleRaw : "",
          difficulty: typeof difficultyRaw === "string" ? difficultyRaw : "Normal",
          difficultyLevel: diffLevelRaw !== undefined ? Number(diffLevelRaw) : 1.0,
          chartHash: typeof chartHashRaw === "string" ? chartHashRaw : "",
          marketChartId: typeof marketChartIdRaw === "string" ? marketChartIdRaw : "",
        },
        nowSec
      );
      const serialized = serializeArenaRoom(room);
      return c.json({ ok: true, room: serialized, ...serialized }, 201);
    } catch (err) {
      const msg = err instanceof Error ? err.message : "Failed to create arena room.";
      return c.json({ ok: false, error: msg }, arenaErrorStatus(msg));
    }
  });

  app.get("/api/v1/rooms", (c) => {
    const { nowSec } = resolveArenaNow(c);
    const limit = Number(c.req.query("limit") || "50");
    const rooms = storage.listArenaRooms(Number.isFinite(limit) ? limit : 50, nowSec);
    return c.json({
      ok: true,
      total: rooms.length,
      rooms: rooms.map(serializeArenaRoom),
    });
  });

  app.post("/api/v1/rooms/:code/join", async (c) => {
    const auth = resolveAuth(c.req.header("Authorization"));
    if (!auth) return c.json({ ok: false, error: "Unauthorized." }, 401);
    try {
      const { nowSec } = resolveArenaNow(c);
      const room = storage.joinArenaRoom(c.req.param("code"), auth.sub, nowSec);
      opts.wsHub?.notifyRoomUpdated(room, "arena.room_state");
      const serialized = serializeArenaRoom(room);
      return c.json({ ok: true, room: serialized, ...serialized });
    } catch (err) {
      const msg = err instanceof Error ? err.message : "Failed to join arena room.";
      return c.json({ ok: false, error: msg }, arenaErrorStatus(msg));
    }
  });

  app.post("/api/v1/rooms/:code/leave", async (c) => {
    const auth = resolveAuth(c.req.header("Authorization"));
    if (!auth) return c.json({ ok: false, error: "Unauthorized." }, 401);
    try {
      const { nowSec } = resolveArenaNow(c);
      const room = storage.leaveArenaRoom(c.req.param("code"), auth.sub, nowSec);
      if (!room) {
        return c.json({ ok: true, deleted: true, room: null });
      }
      opts.wsHub?.notifyRoomUpdated(room, "arena.room_state");
      const serialized = serializeArenaRoom(room);
      return c.json({ ok: true, deleted: false, room: serialized, ...serialized });
    } catch (err) {
      const msg = err instanceof Error ? err.message : "Failed to leave arena room.";
      return c.json({ ok: false, error: msg }, arenaErrorStatus(msg));
    }
  });

  const handleSelectArenaChart = async (c: Context) => {
    const auth = resolveAuth(c.req.header("Authorization"));
    if (!auth) return c.json({ ok: false, error: "Unauthorized." }, 401);
    let body: Record<string, unknown>;
    try {
      body = (await c.req.json()) as Record<string, unknown>;
    } catch {
      return c.json({ ok: false, error: "Invalid JSON body." }, 400);
    }
    try {
      const { nowSec } = resolveArenaNow(c);
      const chartIdRaw = body.chart_id ?? body.chartId;
      const chartTitleRaw = body.chart_title ?? body.chartTitle;
      const difficultyRaw = body.difficulty ?? body.difficulty_name ?? body.difficultyName;
      const diffLevelRaw = body.difficulty_level ?? body.difficultyLevel;
      const chartHashRaw = body.chart_hash ?? body.chartHash;
      const marketChartIdRaw = body.market_chart_id ?? body.marketChartId;

      const room = storage.selectArenaChart(
        c.req.param("code") || "",
        auth.sub,
        {
          chartId: typeof chartIdRaw === "string" ? chartIdRaw : "",
          chartTitle: typeof chartTitleRaw === "string" ? chartTitleRaw : "",
          difficulty: typeof difficultyRaw === "string" ? difficultyRaw : "",
          difficultyLevel: diffLevelRaw !== undefined ? Number(diffLevelRaw) : 1.0,
          chartHash: typeof chartHashRaw === "string" ? chartHashRaw : "",
          marketChartId: typeof marketChartIdRaw === "string" ? marketChartIdRaw : "",
        },
        nowSec
      );
      opts.wsHub?.notifyRoomUpdated(room, "arena.room_state");
      const serialized = serializeArenaRoom(room);
      return c.json({ ok: true, room: serialized, ...serialized });
    } catch (err) {
      const msg = err instanceof Error ? err.message : "Failed to select arena chart.";
      return c.json({ ok: false, error: msg }, arenaErrorStatus(msg));
    }
  };
  app.post("/api/v1/rooms/:code/select", handleSelectArenaChart);
  app.post("/api/v1/rooms/:code/chart", handleSelectArenaChart);

  app.post("/api/v1/rooms/:code/ready", async (c) => {
    const auth = resolveAuth(c.req.header("Authorization"));
    if (!auth) return c.json({ ok: false, error: "Unauthorized." }, 401);
    let body: Record<string, unknown>;
    try {
      body = (await c.req.json()) as Record<string, unknown>;
    } catch {
      return c.json({ ok: false, error: "Invalid JSON body." }, 400);
    }
    try {
      const { nowSec } = resolveArenaNow(c);
      const startRaw = body.start_match ?? body.startMatch ?? body.start;
      const startMatch = startRaw === true || startRaw === 1;
      const readyRaw = body.ready;
      const ready =
        typeof readyRaw === "boolean"
          ? readyRaw
          : typeof readyRaw === "number"
            ? readyRaw !== 0
            : startMatch;
      const room = storage.setArenaReady(c.req.param("code"), auth.sub, ready, startMatch, nowSec);
      opts.wsHub?.notifyRoomUpdated(
        room,
        room.status === "playing" && startMatch ? "arena.match_start" : "arena.room_state"
      );
      const serialized = serializeArenaRoom(room);
      return c.json({ ok: true, room: serialized, ...serialized });
    } catch (err) {
      const msg = err instanceof Error ? err.message : "Failed to update ready state.";
      return c.json({ ok: false, error: msg }, arenaErrorStatus(msg));
    }
  });

  app.post("/api/v1/rooms/:code/progress", async (c) => {
    const auth = resolveAuth(c.req.header("Authorization"));
    if (!auth) return c.json({ ok: false, error: "Unauthorized." }, 401);
    let body: Record<string, unknown>;
    try {
      body = (await c.req.json()) as Record<string, unknown>;
    } catch {
      return c.json({ ok: false, error: "Invalid JSON body." }, 400);
    }
    try {
      const { nowSec } = resolveArenaNow(c);
      const scoreRaw = body.score;
      const accRaw = body.accuracy;
      const comboRaw = body.combo;
      const maxComboRaw = body.max_combo ?? body.maxCombo;
      const gradeRaw = body.grade;
      const finRaw = body.finished ?? body.is_finished ?? body.isFinished;

      const score = typeof scoreRaw === "number" ? scoreRaw : Number(scoreRaw ?? -1);
      const accuracy = typeof accRaw === "number" ? accRaw : Number(accRaw ?? 0);
      const combo = typeof comboRaw === "number" ? comboRaw : Number(comboRaw ?? 0);
      const maxCombo = typeof maxComboRaw === "number" ? maxComboRaw : Number(maxComboRaw ?? combo);
      const grade = typeof gradeRaw === "string" ? gradeRaw : "D";
      const finished =
        typeof finRaw === "boolean" ? finRaw : typeof finRaw === "number" ? finRaw !== 0 : false;

      const room = storage.reportArenaProgress(
        c.req.param("code"),
        auth.sub,
        {
          score,
          accuracy,
          combo,
          maxCombo,
          grade,
          finished,
        },
        nowSec
      );
      opts.wsHub?.notifyRoomUpdated(room, "arena.live_standings", { finishedEvent: finished });
      const serialized = serializeArenaRoom(room);
      return c.json({ ok: true, room: serialized, ...serialized });
    } catch (err) {
      const msg = err instanceof Error ? err.message : "Failed to report arena progress.";
      return c.json({ ok: false, error: msg }, arenaErrorStatus(msg));
    }
  });

  app.post("/api/v1/rooms/:code/chat", async (c) => {
    const auth = resolveAuth(c.req.header("Authorization"));
    if (!auth) return c.json({ ok: false, error: "Unauthorized." }, 401);
    let body: Record<string, unknown>;
    try {
      body = (await c.req.json()) as Record<string, unknown>;
    } catch {
      return c.json({ ok: false, error: "Invalid JSON body." }, 400);
    }
    try {
      const { nowSec, nowMs } = resolveArenaNow(c);
      const rawPhrase = body.phrase_id ?? body.phraseId;
      const phraseId =
        typeof rawPhrase === "number"
          ? rawPhrase
          : typeof rawPhrase === "string" && rawPhrase.trim() !== ""
            ? Number(rawPhrase)
            : NaN;
      const room = storage.sendArenaChat(c.req.param("code"), auth.sub, phraseId, nowSec, nowMs);
      opts.wsHub?.notifyRoomUpdated(room, "arena.chat_message");
      const serialized = serializeArenaRoom(room);
      return c.json({ ok: true, room: serialized, ...serialized });
    } catch (err) {
      const msg = err instanceof Error ? err.message : "Failed to send arena quick chat.";
      return c.json({ ok: false, error: msg }, arenaErrorStatus(msg));
    }
  });

  const handleGetArenaRoomState = (c: Context) => {
    const auth = resolveAuth(c.req.header("Authorization"));
    const { nowSec } = resolveArenaNow(c);
    const room = storage.getArenaRoomState(c.req.param("code") || "", auth?.sub, nowSec);
    if (!room) {
      return c.json({ ok: false, error: "Room not found." }, 404);
    }
    const sinceRaw = c.req.query("since_revision");
    if (sinceRaw !== undefined && sinceRaw.trim() !== "") {
      const sinceRev = Number(sinceRaw);
      if (Number.isFinite(sinceRev) && sinceRev === room.revision) {
        return c.json({ ok: true, unchanged: true, revision: room.revision });
      }
    }
    const serialized = serializeArenaRoom(room);
    return c.json({ ok: true, room: serialized, ...serialized });
  };

  app.get("/api/v1/rooms/:code", handleGetArenaRoomState);
  app.get("/api/v1/rooms/:code/state", handleGetArenaRoomState);

  const serializeProfile = (p: ReturnType<IStorageAdapter["getUserProfile"]> & object) => ({
    user_id: p.userId,
    username: p.username,
    is_guest: p.isGuest,
    bio: p.bio,
    featured_title: p.featuredTitle,
    dan_badge: p.danBadge,
    sakura_rating: p.sakuraRating,
    total_pp: p.totalPP,
    play_count: p.playCount,
    follower_count: p.followerCount,
    rival_count: p.rivalCount,
    is_rival: p.isRival,
    is_mutual: p.isMutual,
    created_at: p.createdAt,
    best_scores: p.bestScores.map((s) => ({
      score_id: s.scoreId,
      chart_id: s.chartId,
      chart_title: s.chartTitle,
      difficulty: s.difficulty,
      difficulty_level: s.difficultyLevel,
      score: s.score,
      accuracy: s.accuracy,
      max_combo: s.maxCombo,
      grade: s.grade,
      pp: s.pp,
      chart_rating: s.chartRating,
      is_full_combo: s.isFullCombo,
      is_all_perfect: s.isAllPerfect,
      has_replay: s.hasReplay,
      played_at: s.playedAt,
    })),
  });

  app.get("/api/v1/users/:id/profile", (c) => {
    const auth = resolveAuth(c.req.header("Authorization"));
    const rawId = c.req.param("id");
    const targetId = rawId === "me" ? (auth?.sub ?? "") : rawId;
    if (rawId === "me" && !targetId) {
      return c.json({ ok: false, error: "Unauthorized." }, 401);
    }
    const profile = storage.getUserProfile(targetId, auth?.sub);
    if (!profile) {
      return c.json({ ok: false, error: "User not found." }, 404);
    }
    return c.json({ ok: true, profile: serializeProfile(profile) });
  });

  const handleUpdateMyProfile = async (c: Context) => {
    const auth = resolveAuth(c.req.header("Authorization"));
    if (!auth) return c.json({ ok: false, error: "Unauthorized." }, 401);
    let body: Record<string, unknown>;
    try {
      body = (await c.req.json()) as Record<string, unknown>;
    } catch {
      return c.json({ ok: false, error: "Invalid JSON body." }, 400);
    }
    try {
      const bioRaw = body.bio;
      const titleRaw = body.featured_title ?? body.featuredTitle;
      const updated = storage.updateUserProfile(auth.sub, {
        bio: typeof bioRaw === "string" ? bioRaw : undefined,
        featuredTitle: typeof titleRaw === "string" ? titleRaw : undefined,
      });
      return c.json({ ok: true, profile: serializeProfile(updated) });
    } catch (err) {
      const msg = err instanceof Error ? err.message : "Invalid profile fields.";
      return c.json({ ok: false, error: msg }, msg.includes("not found") ? 404 : 400);
    }
  };
  app.patch("/api/v1/users/me/profile", handleUpdateMyProfile);
  app.post("/api/v1/users/me/profile", handleUpdateMyProfile);

  app.post("/api/v1/rivals/:id", (c) => {
    const auth = resolveAuth(c.req.header("Authorization"));
    if (!auth) return c.json({ ok: false, error: "Unauthorized." }, 401);
    try {
      const res = storage.addRival(auth.sub, c.req.param("id"));
      return c.json({
        ok: true,
        is_rival: res.isRival,
        is_mutual: res.isMutual,
        rival_count: res.rivalCount,
        follower_count: res.followerCount,
      });
    } catch (err) {
      const msg = err instanceof Error ? err.message : "Failed to add rival.";
      const lower = msg.toLowerCase();
      const code = lower.includes("yourself") ? 400 : lower.includes("not found") ? 404 : 422;
      return c.json({ ok: false, error: msg }, code);
    }
  });

  app.delete("/api/v1/rivals/:id", (c) => {
    const auth = resolveAuth(c.req.header("Authorization"));
    if (!auth) return c.json({ ok: false, error: "Unauthorized." }, 401);
    const res = storage.removeRival(auth.sub, c.req.param("id"));
    return c.json({
      ok: true,
      is_rival: res.isRival,
      rival_count: res.rivalCount,
      follower_count: res.followerCount,
    });
  });

  app.get("/api/v1/rivals", (c) => {
    const auth = resolveAuth(c.req.header("Authorization"));
    if (!auth) return c.json({ ok: false, error: "Unauthorized." }, 401);
    const rivals = storage.listRivals(auth.sub);
    return c.json({
      ok: true,
      total: rivals.length,
      rivals: rivals.map((r) => ({
        user_id: r.userId,
        username: r.username,
        bio: r.bio,
        featured_title: r.featuredTitle,
        dan_badge: r.danBadge,
        sakura_rating: r.sakuraRating,
        total_pp: r.totalPP,
        play_count: r.playCount,
        is_mutual: r.isMutual,
        added_at: r.addedAt,
      })),
    });
  });

  app.get("/api/v1/rankings/rating", (c) => {
    const auth = resolveAuth(c.req.header("Authorization"));
    const limit = Number(c.req.query("limit") || "100");
    const res = storage.getGlobalRatingLadder(Number.isFinite(limit) ? limit : 100, auth?.sub);
    return respondJsonWithETag(c, {
      ok: true,
      my_rank: res.myRank,
      my_rating: res.myRating,
      entries: res.entries.map((e) => ({
        rank: e.rank,
        user_id: e.userId,
        username: e.username,
        featured_title: e.featuredTitle,
        dan_badge: e.danBadge,
        sakura_rating: e.sakuraRating,
        total_pp: e.totalPP,
        play_count: e.playCount,
        is_rival: e.isRival,
      })),
    });
  });

  app.get("/api/v1/season/current", (c) => {
    const auth = resolveAuth(c.req.header("Authorization"));
    try {
      const cur = storage.getCurrentSeason(c.req.query("season_id"), auth?.sub);
      return respondJsonWithETag(c, {
        ok: true,
        season_id: cur.seasonId,
        theme_title: cur.themeTitle,
        stages: cur.stages.map((s) => ({
          slot_index: s.slotIndex,
          slot_role: s.slotRole,
          role_title: s.roleTitle,
          chart_id: s.chartId,
          chart_title: s.chartTitle,
          difficulty: s.difficulty,
          difficulty_level: s.difficultyLevel,
          max_stage_sp: s.maxStageSP,
        })),
        my_standing: cur.myStanding
          ? {
              stage_scores: cur.myStanding.stageScores,
              stage_accuracies: cur.myStanding.stageAccuracies,
              stage_sp: cur.myStanding.stageSP,
              total_sp: cur.myStanding.totalSP,
              rank_tier: cur.myStanding.rankTier,
              tier_index: cur.myStanding.tierIndex,
              next_tier_name: cur.myStanding.nextTierName,
              next_tier_threshold: cur.myStanding.nextTierThreshold,
              sp_to_next_tier: cur.myStanding.spToNextTier,
              rank: cur.myStanding.rank,
            }
          : null,
      });
    } catch (err) {
      const msg = err instanceof Error ? err.message : "Invalid season request.";
      return c.json({ ok: false, error: msg }, 400);
    }
  });

  app.post("/api/v1/season/submit", async (c) => {
    const auth = resolveAuth(c.req.header("Authorization"));
    if (!auth) return c.json({ ok: false, error: "Unauthorized." }, 401);
    let body: Record<string, unknown>;
    try {
      body = (await c.req.json()) as Record<string, unknown>;
    } catch {
      return c.json({ ok: false, error: "Invalid JSON body." }, 400);
    }
    try {
      const sub: ScoreSubmission = {
        chartId: String(body.chart_id ?? body.chartId ?? ""),
        chartTitle: String(body.chart_title ?? body.chartTitle ?? ""),
        chartHash: String(body.chart_hash ?? body.chartHash ?? ""),
        difficulty: String(body.difficulty ?? ""),
        difficultyLevel: Number(body.difficulty_level ?? body.difficultyLevel ?? 0),
        score: Number(body.score ?? 0),
        accuracy: Number(body.accuracy ?? 0),
        maxCombo: Number(body.max_combo ?? body.maxCombo ?? 0),
        grade: String(body.grade ?? "D"),
        perfectCount: Number(body.perfect_count ?? 0),
        greatCount: Number(body.great_count ?? 0),
        goodCount: Number(body.good_count ?? 0),
        badCount: Number(body.bad_count ?? 0),
        missCount: Number(body.miss_count ?? 0),
        totalJudgments: Number(body.total_judgments ?? 0),
        synergyCount: Number(body.synergy_count ?? 0),
        isFullCombo: Boolean(body.is_full_combo ?? body.isFullCombo),
        isAllPerfect: Boolean(body.is_all_perfect ?? body.isAllPerfect),
        assisted: Boolean(body.assisted),
        playbackRate: body.playback_rate !== undefined ? Number(body.playback_rate) : 1.0,
        replayData: typeof body.replay_data === "string" ? body.replay_data : undefined,
      };
      const seasonId = typeof body.season_id === "string" ? body.season_id : undefined;
      const res = storage.submitSeasonScore(auth.sub, sub, seasonId);
      return c.json({
        ok: true,
        season_id: res.seasonId,
        slot_index: res.slotIndex,
        stage_sp: res.stageSP,
        total_sp: res.totalSP,
        rank_tier: res.rankTier,
        tier_index: res.tierIndex,
        rank: res.rank,
        new_best: res.newBest,
      });
    } catch (err) {
      const msg = err instanceof Error ? err.message : "Season score rejected.";
      return c.json({ ok: false, error: msg }, 422);
    }
  });

  app.get("/api/v1/season/leaderboard", (c) => {
    const auth = resolveAuth(c.req.header("Authorization"));
    try {
      const limit = Number(c.req.query("limit") || "100");
      const res = storage.getSeasonLeaderboard(
        c.req.query("season_id"),
        Number.isFinite(limit) ? limit : 100,
        auth?.sub
      );
      return respondJsonWithETag(c, {
        ok: true,
        season_id: res.seasonId,
        my_rank: res.myRank,
        entries: res.entries.map((e) => ({
          rank: e.rank,
          user_id: e.userId,
          username: e.username,
          featured_title: e.featuredTitle,
          dan_badge: e.danBadge,
          total_sp: e.totalSP,
          rank_tier: e.rankTier,
          stage_sp: e.stageSP,
        })),
      });
    } catch (err) {
      const msg = err instanceof Error ? err.message : "Failed to fetch season leaderboard.";
      return c.json({ ok: false, error: msg }, 400);
    }
  });

  return app;
}

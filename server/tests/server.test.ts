import assert from "node:assert/strict";
import crypto from "node:crypto";
import fs from "node:fs";
import http from "node:http";
import os from "node:os";
import path from "node:path";
import { DatabaseSync } from "node:sqlite";
import type { Duplex } from "node:stream";
import { fileURLToPath } from "node:url";
import test from "node:test";
import { serve } from "@hono/node-server";
import { computeDailyChallenge, createApp, REFRESH_GRACE_WINDOW_SEC } from "../src/app.js";
import { DEFAULT_JWT_TTL_SEC, hashRefreshToken, REFRESH_TOKEN_TTL_SEC, verifyJwt } from "../src/auth.js";
import { resolveJwtSecret } from "../src/index.js";
import { computeChartRating, PostgresCompatibleAdapter, SqliteStorageAdapter } from "../src/storage/index.js";
import { createArenaWsHub, LIVE_SCORE_THROTTLE_MS, WS_MAGIC_GUID } from "../src/ws_hub.js";
import { createStoreZipArchive, extractSakuraMediaAssets } from "../src/zip_validator.js";

test("Sakura Online Server v1.1.0 Auth, Anti-Cheat Scores, Leaderboards & Replays", async () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), "sakura-srv-test-"));
  const storage = new SqliteStorageAdapter(tmpDir);
  const app = createApp({ storage, jwtSecret: "unit-test-secret", serverVersion: "v1.1.0" });

  try {
    // 1. Health & version
    const healthRes = await app.request("/api/v1/health");
    assert.equal(healthRes.status, 200);
    const healthJson = (await healthRes.json()) as { ok: boolean; mode: string; version: string };
    assert.equal(healthJson.ok, true);
    assert.equal(healthJson.mode, "sqlite");

    const verRes = await app.request("/api/v1/version");
    assert.equal(verRes.status, 200);
    const verJson = (await verRes.json()) as { tag_name: string };
    assert.equal(verJson.tag_name, "v1.1.0");

    // 2. Guest creation
    const guestRes = await app.request("/api/v1/auth/guest", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ nickname: "SakuraGuest" }),
    });
    assert.equal(guestRes.status, 201);
    const guestData = (await guestRes.json()) as { token: string; user: { username: string; is_guest: boolean } };
    assert.equal(guestData.user.is_guest, true);
    assert.match(guestData.user.username, /^SakuraGuest_/);

    // 3. Register + Login + Me
    const regRes = await app.request("/api/v1/auth/register", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ username: "Kaguya", password: "sakura12345" }),
    });
    assert.equal(regRes.status, 201);

    const dupRes = await app.request("/api/v1/auth/register", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ username: "kaguya", password: "sakura12345" }),
    });
    assert.equal(dupRes.status, 409);

    const loginRes = await app.request("/api/v1/auth/login", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ username: "Kaguya", password: "sakura12345" }),
    });
    assert.equal(loginRes.status, 200);
    const loginData = (await loginRes.json()) as { token: string; user: { id: string; username: string } };

    const meRes = await app.request("/api/v1/auth/me", {
      headers: { Authorization: `Bearer ${loginData.token}` },
    });
    assert.equal(meRes.status, 200);

    // 4. Reject assisted or tampered scores
    const assistedRes = await app.request("/api/v1/scores", {
      method: "POST",
      headers: {
        "Content-Type": "application/json",
        Authorization: `Bearer ${loginData.token}`,
      },
      body: JSON.stringify({
        chart_id: "sakura_breath",
        chart_hash: "123456789",
        difficulty: "Expert",
        difficulty_level: 9.5,
        score: 995000,
        accuracy: 99.5,
        max_combo: 200,
        grade: "S",
        perfect_count: 198,
        great_count: 2,
        good_count: 0,
        bad_count: 0,
        miss_count: 0,
        total_judgments: 200,
        assisted: true,
      }),
    });
    assert.equal(assistedRes.status, 422);

    const overCapRes = await app.request("/api/v1/scores", {
      method: "POST",
      headers: {
        "Content-Type": "application/json",
        Authorization: `Bearer ${loginData.token}`,
      },
      body: JSON.stringify({
        chart_id: "sakura_breath",
        chart_hash: "123456789",
        difficulty: "Expert",
        difficulty_level: 9.5,
        score: 1050000,
        accuracy: 100.0,
        max_combo: 200,
        grade: "SS",
        perfect_count: 200,
        great_count: 0,
        good_count: 0,
        bad_count: 0,
        miss_count: 0,
        total_judgments: 200,
        assisted: false,
      }),
    });
    assert.equal(overCapRes.status, 422);

    // 5. Submit valid score + .skr replay for registered user & guest user
    const replayPayload = JSON.stringify({
      format: "sakura-replay",
      version: 2,
      chart_id: "sakura_breath",
      chart_hash: "123456789",
      difficulty: 2,
      rate: 1.0,
      start_ms: 0,
      inputs: [[1000, 0, 0, 0, 0], [1080, 1, 0, 0, 0]],
    });

    const score1Res = await app.request("/api/v1/scores", {
      method: "POST",
      headers: {
        "Content-Type": "application/json",
        Authorization: `Bearer ${guestData.token}`,
      },
      body: JSON.stringify({
        chart_id: "sakura_breath",
        chart_title: "Sakura Breath",
        chart_hash: "123456789",
        difficulty: "Expert",
        difficulty_level: 9.5,
        score: 960000,
        accuracy: 97.5,
        max_combo: 180,
        grade: "S",
        perfect_count: 190,
        great_count: 10,
        good_count: 0,
        bad_count: 0,
        miss_count: 0,
        total_judgments: 200,
        is_full_combo: true,
        is_all_perfect: false,
        assisted: false,
        replay_data: replayPayload,
      }),
    });
    assert.equal(score1Res.status, 201);

    const score2Res = await app.request("/api/v1/scores", {
      method: "POST",
      headers: {
        "Content-Type": "application/json",
        Authorization: `Bearer ${loginData.token}`,
      },
      body: JSON.stringify({
        chart_id: "sakura_breath",
        chart_title: "Sakura Breath",
        chart_hash: "123456789",
        difficulty: "Expert",
        difficulty_level: 9.5,
        score: 998500,
        accuracy: 99.85,
        max_combo: 200,
        grade: "S",
        perfect_count: 199,
        great_count: 1,
        good_count: 0,
        bad_count: 0,
        miss_count: 0,
        total_judgments: 200,
        synergy_count: 6,
        is_full_combo: true,
        is_all_perfect: false,
        assisted: false,
        replay_data: replayPayload,
      }),
    });
    assert.equal(score2Res.status, 201);
    const score2Json = (await score2Res.json()) as { score_id: string; rank: number; pp: number; new_best: boolean };
    assert.equal(score2Json.rank, 1);
    assert.equal(score2Json.new_best, true);
    assert.ok(score2Json.pp > 250);

    // 6. Leaderboard deduplication & rank check
    const lbRes = await app.request("/api/v1/leaderboards/sakura_breath?difficulty=Expert&limit=10", {
      headers: { Authorization: `Bearer ${guestData.token}` },
    });
    assert.equal(lbRes.status, 200);
    const lbJson = (await lbRes.json()) as {
      my_rank: number;
      entries: Array<{ rank: number; username: string; score: number; has_replay: boolean; score_id: string }>;
    };
    assert.equal(lbJson.my_rank, 2);
    assert.equal(lbJson.entries.length, 2);
    assert.equal(lbJson.entries[0].username, "Kaguya");
    assert.equal(lbJson.entries[0].score, 998500);
    assert.equal(lbJson.entries[0].has_replay, true);

    // 7. Replay download
    const repRes = await app.request(`/api/v1/replays/${score2Json.score_id}`);
    assert.equal(repRes.status, 200);
    const repText = await repRes.text();
    assert.equal(repText, replayPayload);
  } finally {
    storage.close();
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }

  // Dual-mode PostgresCompatibleAdapter check
  const pgTmp = fs.mkdtempSync(path.join(os.tmpdir(), "sakura-pg-test-"));
  const pgAdapter = new PostgresCompatibleAdapter("postgres://localhost:5432/sakura", pgTmp);
  try {
    assert.equal(pgAdapter.mode, "postgres");
  } finally {
    pgAdapter.close();
    fs.rmSync(pgTmp, { recursive: true, force: true });
  }
});

test("Sakura Online Server v1.2.0 Chart Market & Cloud Sync", async () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), "sakura-v120-test-"));
  const storage = new SqliteStorageAdapter(tmpDir);
  const app = createApp({ storage, jwtSecret: "v120-test-secret" });

  try {
    const regRes = await app.request("/api/v1/auth/register", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ username: "CharterAoi", password: "sakura123456" }),
    });
    assert.equal(regRes.status, 201);
    const { token } = (await regRes.json()) as { token: string };

    const guestRes = await app.request("/api/v1/auth/guest", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ nickname: "Reviewer" }),
    });
    const { token: guestToken } = (await guestRes.json()) as { token: string };

    // Reject path-traversal archive
    const badZip = createStoreZipArchive({
      "../evil.txt": "nope",
    });
    const badUpload = await app.request("/api/v1/charts", {
      method: "POST",
      headers: { Authorization: `Bearer ${token}`, "Content-Type": "application/octet-stream" },
      body: new Uint8Array(badZip),
    });
    assert.equal(badUpload.status, 422);

    // Build valid .sakura archive
    const infoJson = JSON.stringify({
      id: "moonlit_bloom",
      title: "Moonlit Bloom",
      artist: "Sakura Sound Team",
      charter: "CharterAoi",
      bpm: 176,
      audio: "track.wav",
      tags: ["electronic", "featured"],
      difficulties: [
        { name: "Normal", level: 4.5, chart_file: "normal.json" },
        { name: "Master", level: 11.2, chart_file: "master.json" },
      ],
    });
    const normalChart = JSON.stringify({ offset: 0, bpm: 176, keyboard_notes: [{ lane: 0, time: 500, duration: 0 }, { lane: 2, time: 900, duration: 0 }], mouse_notes: [] });
    const masterChart = JSON.stringify({ version: 3, offset: 0, bpm: 176, keyboard_notes: [{ lane: 1, time: 400, duration: 0 }, { lane: 4, time: 700, duration: 300, link_id: 1 }], mouse_notes: [{ time: 700, x: 0.5, y: 0.5, slider_duration: 0, link_id: 1, require_lane: 4 }] });
    const validZip = createStoreZipArchive({
      "info.json": infoJson,
      "normal.json": normalChart,
      "master.json": masterChart,
      "track.wav": "RIFF____WAVEfmt ",
    });
    const expectedSha256 = crypto.createHash("sha256").update(validZip).digest("hex");

    const upRes = await app.request("/api/v1/charts?description=Atmospheric%20stream%20chart", {
      method: "POST",
      headers: { Authorization: `Bearer ${token}`, "Content-Type": "application/octet-stream" },
      body: new Uint8Array(validZip),
    });
    assert.equal(upRes.status, 201);
    const upJson = (await upRes.json()) as { chart: { id: string; package_sha256: string; max_level: number } };
    assert.equal(upJson.chart.id, "moonlit_bloom");
    assert.equal(upJson.chart.package_sha256, expectedSha256);
    assert.equal(upJson.chart.max_level, 11.2);

    // Search & filter
    const listRes = await app.request("/api/v1/charts?q=Moonlit&tag=featured&minLevel=10&sort=newest");
    assert.equal(listRes.status, 200);
    const listJson = (await listRes.json()) as { total: number; charts: Array<{ id: string }> };
    assert.equal(listJson.total, 1);
    assert.equal(listJson.charts[0].id, "moonlit_bloom");

    // Rate & idempotent update
    const rate1 = await app.request("/api/v1/charts/moonlit_bloom/rate", {
      method: "POST",
      headers: { Authorization: `Bearer ${token}`, "Content-Type": "application/json" },
      body: JSON.stringify({ rating: 5, comment: "Super fun flow!" }),
    });
    assert.equal(rate1.status, 200);

    const rate2 = await app.request("/api/v1/charts/moonlit_bloom/rate", {
      method: "POST",
      headers: { Authorization: `Bearer ${guestToken}`, "Content-Type": "application/json" },
      body: JSON.stringify({ rating: 3, comment: "Tricky ending" }),
    });
    assert.equal(rate2.status, 200);
    const rate2Json = (await rate2.json()) as { rating_avg: number; rating_count: number };
    assert.equal(rate2Json.rating_count, 2);
    assert.equal(rate2Json.rating_avg, 4.0);

    // Download & verify SHA-256 + download count increment
    const dlRes = await app.request("/api/v1/charts/moonlit_bloom/download");
    assert.equal(dlRes.status, 200);
    assert.equal(dlRes.headers.get("X-Sakura-Sha256"), expectedSha256);
    const dlBytes = Buffer.from(await dlRes.arrayBuffer());
    assert.equal(crypto.createHash("sha256").update(dlBytes).digest("hex"), expectedSha256);

    const detailRes = await app.request("/api/v1/charts/moonlit_bloom");
    const detailJson = (await detailRes.json()) as { chart: { downloads: number }; ratings: unknown[] };
    assert.equal(detailJson.chart.downloads, 1);
    assert.equal(detailJson.ratings.length, 2);

    // Cloud Sync idempotent merge
    const push1 = await app.request("/api/v1/sync/push", {
      method: "POST",
      headers: { Authorization: `Bearer ${token}`, "Content-Type": "application/json" },
      body: JSON.stringify({
        scores: [{
          chart_id: "moonlit_bloom", chart_title: "Moonlit Bloom", chart_hash: "hash_mb_m",
          difficulty: "Master", difficulty_level: 11.2, score: 950000, accuracy: 96.4,
          max_combo: 120, grade: "S", perfect_count: 110, great_count: 10, good_count: 0, bad_count: 0, miss_count: 0,
          is_full_combo: true, is_all_perfect: false, played_at: 1700000100,
        }],
        achievements: [{ id: "first_clear", unlocked_at: 1700000200 }],
        settings: { note_speed: 6.5, audio_offset: -8 },
        settings_updated_at: 1700000300,
      }),
    });
    assert.equal(push1.status, 200);

    // Push lower score + earlier achievement timestamp -> keeps higher score (950000) & earliest unlock (1700000050)
    const push2 = await app.request("/api/v1/sync/push", {
      method: "POST",
      headers: { Authorization: `Bearer ${token}`, "Content-Type": "application/json" },
      body: JSON.stringify({
        scores: [{
          chart_id: "moonlit_bloom", chart_title: "Moonlit Bloom", chart_hash: "hash_mb_m",
          difficulty: "Master", difficulty_level: 11.2, score: 910000, accuracy: 93.0,
          max_combo: 90, grade: "A", perfect_count: 95, great_count: 25, good_count: 0, bad_count: 0, miss_count: 0,
          is_full_combo: false, is_all_perfect: false, played_at: 1700000400,
        }],
        achievements: [
          { id: "first_clear", unlocked_at: 1700000050 },
          { id: "full_combo_1", unlocked_at: 1700000500 },
        ],
        settings: { note_speed: 5.0 },
        settings_updated_at: 1700000100,
      }),
    });
    assert.equal(push2.status, 200);

    const pullRes = await app.request("/api/v1/sync/pull", {
      headers: { Authorization: `Bearer ${token}` },
    });
    assert.equal(pullRes.status, 200);
    const pullJson = (await pullRes.json()) as {
      scores: Array<{ score: number; is_full_combo: boolean }>;
      achievements: Array<{ id: string; unlocked_at: number }>;
      settings: { note_speed: number };
    };
    assert.equal(pullJson.scores.length, 1);
    assert.equal(pullJson.scores[0].score, 950000);
    assert.equal(pullJson.scores[0].is_full_combo, true);
    assert.equal(pullJson.achievements.length, 2);
    assert.equal(pullJson.achievements[0].id, "first_clear");
    assert.equal(pullJson.achievements[0].unlocked_at, 1700000050);
    assert.equal(pullJson.settings.note_speed, 6.5);
  } finally {
    storage.close();
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test("Sakura Online Server v1.4.0 Daily Challenge, Dan Badge Sync & Multi-Collection Union Sync", async () => {
  const tmpDir = path.join(process.cwd(), `.sakura-v140-test-${crypto.randomUUID()}`);
  fs.mkdirSync(tmpDir, { recursive: true });

  // Pre-seed legacy users table without dan_badge to verify PRAGMA migration
  {
    const legacyDb = new DatabaseSync(path.join(tmpDir, "online.db"));
    legacyDb.exec(`
      CREATE TABLE users (
        id TEXT PRIMARY KEY,
        username TEXT NOT NULL UNIQUE COLLATE NOCASE,
        password_hash TEXT NOT NULL,
        is_guest INTEGER NOT NULL DEFAULT 0,
        created_at INTEGER NOT NULL
      );
    `);
    legacyDb.close();
  }

  const storage = new SqliteStorageAdapter(tmpDir);
  const app = createApp({ storage, jwtSecret: "v140-test-secret", serverVersion: "v1.4.0" });

  try {
    // 1. Deterministic FNV-1a Daily Challenge validation
    const defaultSpec = computeDailyChallenge();
    assert.match(defaultSpec.date, /^\d{4}-\d{2}-\d{2}$/);
    const specA = computeDailyChallenge("2026-11-26");
    const specA2 = computeDailyChallenge("2026-11-26");
    assert.deepEqual(specA, specA2);
    assert.throws(() => computeDailyChallenge("2026/11/26"));

    const badDailyRes = await app.request("/api/v1/daily?date=bad-date");
    assert.equal(badDailyRes.status, 400);

    // 2. Register + Guest auth include dan_badge
    const regRes = await app.request("/api/v1/auth/register", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ username: "SakuraKaiden", password: "sakura123456" }),
    });
    assert.equal(regRes.status, 201);
    const regJson = (await regRes.json()) as {
      token: string;
      user: { id: string; username: string; dan_badge: string };
    };
    assert.equal(regJson.user.dan_badge, "");

    const guestRes = await app.request("/api/v1/auth/guest", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ nickname: "Challenger" }),
    });
    assert.equal(guestRes.status, 201);
    const guestJson = (await guestRes.json()) as {
      token: string;
      user: { dan_badge: string };
    };
    assert.equal(guestJson.user.dan_badge, "");

    // 3. Dan badge sync (highest cleared dan_rank wins; failed higher dan does not overwrite)
    const syncDan1 = await app.request("/api/v1/sync/push", {
      method: "POST",
      headers: { Authorization: `Bearer ${regJson.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({
        scores: [],
        achievements: [],
        course_records: [
          {
            course_id: "dan_shodan",
            badge_text: "初段",
            dan_rank: 1,
            total_score: 2850000,
            avg_accuracy: 96.5,
            remaining_life: 72.0,
            cleared: true,
            cleared_at: 1700010000,
          },
          {
            course_id: "dan_kaiden",
            badge_text: "皆传",
            dan_rank: 11,
            total_score: 1800000,
            avg_accuracy: 88.0,
            remaining_life: 0.0,
            cleared: false,
            cleared_at: 0,
          },
        ],
        settings: {
          note_speed: 6.5,
          collections: [
            { id: "col_fav", name: "Favorites", chart_ids: ["sakura_awakening", "starry_sky"], updated_at: 1700010000 },
            { id: "col_dojo", name: "Dojo Prep", chart_ids: ["instant_bloom"], updated_at: 1700010000 },
          ],
        },
        settings_updated_at: 1700010000,
      }),
    });
    assert.equal(syncDan1.status, 200);

    const meAfterShodan = await app.request("/api/v1/auth/me", {
      headers: { Authorization: `Bearer ${regJson.token}` },
    });
    const meShodanJson = (await meAfterShodan.json()) as { user: { dan_badge: string } };
    assert.equal(meShodanJson.user.dan_badge, "初段");

    // Clear Kaiden (rank 11) and also push lower Nidan (rank 2) + multi-collection union on timestamp tie
    const syncDan2 = await app.request("/api/v1/sync/push", {
      method: "POST",
      headers: { Authorization: `Bearer ${regJson.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({
        scores: [],
        achievements: [],
        course_records: [
          {
            course_id: "dan_kaiden",
            badge_text: "皆传",
            dan_rank: 11,
            total_score: 2965000,
            avg_accuracy: 99.1,
            remaining_life: 44.5,
            cleared: true,
            cleared_at: 1700020000,
          },
          {
            course_id: "dan_nidan",
            badge_text: "二段",
            dan_rank: 2,
            total_score: 2900000,
            avg_accuracy: 97.8,
            remaining_life: 85.0,
            cleared: true,
            cleared_at: 1700020500,
          },
        ],
        settings: {
          note_speed: 7.0,
          collections: [
            { id: "col_fav", name: "Favorites", chart_ids: ["starry_sky", "flowing_petals"], updated_at: 1700010000 },
            { id: "col_chill", name: "Chill", chart_ids: ["sakura_breath"], updated_at: 1700010000 },
          ],
        },
        settings_updated_at: 1700010000,
      }),
    });
    assert.equal(syncDan2.status, 200);

    const loginRes = await app.request("/api/v1/auth/login", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ username: "SakuraKaiden", password: "sakura123456" }),
    });
    const loginJson = (await loginRes.json()) as { user: { dan_badge: string } };
    assert.equal(loginJson.user.dan_badge, "皆传");

    const pullRes = await app.request("/api/v1/sync/pull", {
      headers: { Authorization: `Bearer ${regJson.token}` },
    });
    assert.equal(pullRes.status, 200);
    const pullJson = (await pullRes.json()) as {
      course_records: Array<{ course_id: string; badge_text: string; dan_rank: number; cleared: boolean }>;
      settings: {
        note_speed: number;
        collections: Array<{ id: string; name: string; chart_ids: string[] }>;
      };
    };
    assert.equal(pullJson.course_records.length, 3);
    const kaidenRec = pullJson.course_records.find((c) => c.course_id === "dan_kaiden");
    assert.ok(kaidenRec);
    assert.equal(kaidenRec.cleared, true);
    assert.equal(pullJson.settings.note_speed, 7.0);
    assert.equal(pullJson.settings.collections.length, 3);
    const favCol = pullJson.settings.collections.find((c) => c.id === "col_fav");
    assert.ok(favCol);
    assert.deepEqual(favCol.chart_ids, ["sakura_awakening", "starry_sky", "flowing_petals"]);

    // 4. Daily Challenge GET, POST score validation, ranking & dan_badge exposure
    const targetDate = "2026-11-26";
    const dailyGet1 = await app.request(`/api/v1/daily?date=${targetDate}&limit=20`);
    assert.equal(dailyGet1.status, 200);
    const dailyInfo1 = (await dailyGet1.json()) as {
      ok: boolean;
      daily: {
        date: string;
        chart_id: string;
        chart_title: string;
        difficulty: string;
        difficulty_level: number;
        goal_text: string;
        target_score: number;
      };
      my_rank: number | null;
      entries: unknown[];
    };
    assert.equal(dailyInfo1.ok, true);
    assert.equal(dailyInfo1.daily.date, targetDate);
    assert.equal(dailyInfo1.daily.chart_id, specA.chartId);
    assert.equal(dailyInfo1.daily.difficulty, specA.difficulty);
    assert.equal(dailyInfo1.my_rank, null);
    assert.equal(dailyInfo1.entries.length, 0);

    // Reject wrong chart/difficulty on daily endpoint
    const mismatchRes = await app.request("/api/v1/daily/scores", {
      method: "POST",
      headers: { Authorization: `Bearer ${regJson.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({
        date: targetDate,
        chart_id: "wrong_chart_id",
        chart_hash: "hash_daily",
        difficulty: specA.difficulty,
        difficulty_level: specA.difficultyLevel,
        score: 980000,
        accuracy: 99.0,
        max_combo: 200,
        grade: "S",
        perfect_count: 198,
        great_count: 2,
        good_count: 0,
        bad_count: 0,
        miss_count: 0,
        total_judgments: 200,
        assisted: false,
      }),
    });
    assert.equal(mismatchRes.status, 422);

    // Submit valid daily scores for guest & Kaiden user
    const guestDailySubmit = await app.request("/api/v1/daily/scores", {
      method: "POST",
      headers: { Authorization: `Bearer ${guestJson.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({
        date: targetDate,
        chart_id: specA.chartId,
        chart_title: specA.chartTitle,
        chart_hash: "hash_daily",
        difficulty: specA.difficulty,
        difficulty_level: specA.difficultyLevel,
        score: 952000,
        accuracy: 97.2,
        max_combo: 175,
        grade: "S",
        perfect_count: 188,
        great_count: 12,
        good_count: 0,
        bad_count: 0,
        miss_count: 0,
        total_judgments: 200,
        is_full_combo: true,
        is_all_perfect: false,
        assisted: false,
      }),
    });
    assert.equal(guestDailySubmit.status, 201);
    const guestDailyJson = (await guestDailySubmit.json()) as { ok: boolean; date: string; rank: number; new_best: boolean };
    assert.equal(guestDailyJson.ok, true);
    assert.equal(guestDailyJson.date, targetDate);
    assert.equal(guestDailyJson.rank, 1);
    assert.equal(guestDailyJson.new_best, true);

    const kaidenDailySubmit = await app.request("/api/v1/daily/scores", {
      method: "POST",
      headers: { Authorization: `Bearer ${regJson.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({
        date: targetDate,
        chart_id: specA.chartId,
        chart_title: specA.chartTitle,
        chart_hash: "hash_daily",
        difficulty: specA.difficulty,
        difficulty_level: specA.difficultyLevel,
        score: 992000,
        accuracy: 99.6,
        max_combo: 200,
        grade: "S",
        perfect_count: 199,
        great_count: 1,
        good_count: 0,
        bad_count: 0,
        miss_count: 0,
        total_judgments: 200,
        is_full_combo: true,
        is_all_perfect: false,
        assisted: false,
      }),
    });
    assert.equal(kaidenDailySubmit.status, 201);
    const kaidenDailyJson = (await kaidenDailySubmit.json()) as { ok: boolean; date: string; rank: number; new_best: boolean };
    assert.equal(kaidenDailyJson.rank, 1);
    assert.equal(kaidenDailyJson.new_best, true);

    const dailyLbRes = await app.request(`/api/v1/daily/leaderboard?date=${targetDate}&limit=50`, {
      headers: { Authorization: `Bearer ${guestJson.token}` },
    });
    assert.equal(dailyLbRes.status, 200);
    const dailyLbJson = (await dailyLbRes.json()) as {
      ok: boolean;
      date: string;
      my_rank: number;
      entries: Array<{ rank: number; username: string; dan_badge: string; score: number }>;
    };
    assert.equal(dailyLbJson.ok, true);
    assert.equal(dailyLbJson.date, targetDate);
    assert.equal(dailyLbJson.my_rank, 2);
    assert.equal(dailyLbJson.entries.length, 2);
    assert.equal(dailyLbJson.entries[0].username, "SakuraKaiden");
    assert.equal(dailyLbJson.entries[0].dan_badge, "皆传");
    assert.equal(dailyLbJson.entries[1].dan_badge, "");

    // Also verify standard chart leaderboard exposes dan_badge
    const normalScoreRes = await app.request("/api/v1/scores", {
      method: "POST",
      headers: { Authorization: `Bearer ${regJson.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({
        chart_id: specA.chartId,
        chart_title: specA.chartTitle,
        chart_hash: "hash_std",
        difficulty: specA.difficulty,
        difficulty_level: specA.difficultyLevel,
        score: 995000,
        accuracy: 99.7,
        max_combo: 200,
        grade: "S",
        perfect_count: 199,
        great_count: 1,
        good_count: 0,
        bad_count: 0,
        miss_count: 0,
        total_judgments: 200,
        is_full_combo: true,
        is_all_perfect: false,
        assisted: false,
      }),
    });
    assert.equal(normalScoreRes.status, 201);

    const stdLbRes = await app.request(`/api/v1/leaderboards/${specA.chartId}?difficulty=${specA.difficulty}`);
    const stdLbJson = (await stdLbRes.json()) as { entries: Array<{ username: string; dan_badge: string }> };
    assert.equal(stdLbJson.entries[0].username, "SakuraKaiden");
    assert.equal(stdLbJson.entries[0].dan_badge, "皆传");
  } finally {
    storage.close();
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test("Sakura Online Server v1.6.0 Multiplayer Arena Rooms & Podium Ranking", async () => {
  const tmpDir = path.join(process.cwd(), `.sakura-v160-test-${crypto.randomUUID()}`);
  fs.mkdirSync(tmpDir, { recursive: true });
  const storage = new SqliteStorageAdapter(tmpDir);
  const app = createApp({ storage, jwtSecret: "v160-test-secret", serverVersion: "v1.6.0" });

  try {
    // Verify real-song Daily Challenge pool contains no deleted procedural song IDs
    const deletedProcedural = new Set(["spring_breeze", "cherry_blossom", "digital_dream"]);
    for (let day = 1; day <= 60; day++) {
      const d = `2026-${String(Math.ceil(day / 30)).padStart(2, "0")}-${String(((day - 1) % 28) + 1).padStart(2, "0")}`;
      const spec = computeDailyChallenge(d);
      assert.equal(deletedProcedural.has(spec.chartId), false);
    }

    // 1. Register host (with Kaiden badge) + 2 contenders
    const hostReg = await app.request("/api/v1/auth/register", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ username: "ArenaHost", password: "sakura123456" }),
    });
    assert.equal(hostReg.status, 201);
    const hostAuth = (await hostReg.json()) as { token: string; user: { id: string; username: string } };

    await app.request("/api/v1/sync/push", {
      method: "POST",
      headers: { Authorization: `Bearer ${hostAuth.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({
        scores: [],
        achievements: [],
        course_records: [{
          course_id: "dan_kaiden",
          badge_text: "皆传",
          dan_rank: 11,
          total_score: 2980000,
          avg_accuracy: 99.4,
          remaining_life: 60,
          cleared: true,
          cleared_at: 1700050000,
        }],
      }),
    });

    const p2Reg = await app.request("/api/v1/auth/register", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ username: "RivalRin", password: "sakura123456" }),
    });
    assert.equal(p2Reg.status, 201);
    const p2Auth = (await p2Reg.json()) as { token: string; user: { id: string; username: string } };

    const p3Guest = await app.request("/api/v1/auth/guest", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ nickname: "PetalMiku" }),
    });
    assert.equal(p3Guest.status, 201);
    const p3Auth = (await p3Guest.json()) as { token: string; user: { id: string; username: string } };

    // 2. Create Arena room (201, 6-char uppercase alphanumeric code, host ready=true)
    type RoomJson = {
      code: string;
      name: string;
      host_id: string;
      host_name: string;
      status: string;
      chart_id: string;
      chart_title: string;
      difficulty: string;
      difficulty_level: number;
      chart_hash: string;
      started_at: number;
      updated_at: number;
      players: Array<{
        user_id: string;
        username: string;
        dan_badge: string;
        is_host: boolean;
        ready: boolean;
        finished: boolean;
        score: number;
        accuracy: number;
        combo: number;
        max_combo: number;
        grade: string;
        placement: number;
      }>;
    };

    const createRes = await app.request("/api/v1/rooms", {
      method: "POST",
      headers: { Authorization: `Bearer ${hostAuth.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({
        name: "Sakura Grand Finals",
        chart_id: "sakura_awakening",
        chart_title: "樱光初醒",
        difficulty: "Hard",
        difficulty_level: 7.0,
        chart_hash: "hash_sa_h",
      }),
    });
    assert.equal(createRes.status, 201);
    const createdBody = (await createRes.json()) as { ok: boolean; room: RoomJson } & RoomJson;
    assert.equal(createdBody.ok, true);
    const code = createdBody.code;
    assert.match(code, /^[A-Z0-9]{6}$/);
    assert.equal(createdBody.status, "waiting");
    assert.equal(createdBody.host_id, hostAuth.user.id);
    assert.equal(createdBody.players.length, 1);
    assert.equal(createdBody.players[0].is_host, true);
    assert.equal(createdBody.players[0].ready, true);
    assert.equal(createdBody.players[0].dan_badge, "皆传");
    assert.equal(createdBody.players[0].placement, 1);

    // Seed an expired room (>7200s old) and verify GET /api/v1/rooms filters it out
    storage.db.prepare(`
      INSERT INTO arena_rooms (code, name, host_id, host_name, status, chart_id, chart_title, difficulty, difficulty_level, chart_hash, started_at, updated_at)
      VALUES ('OLD999', 'Expired Lobby', ?, 'ArenaHost', 'waiting', 'starry_sky', '繁星', 'Hard', 6.5, '', 0, ?)
    `).run(hostAuth.user.id, Math.floor(Date.now() / 1000) - 8000);

    const listRes1 = await app.request("/api/v1/rooms");
    assert.equal(listRes1.status, 200);
    const listBody1 = (await listRes1.json()) as { ok: boolean; rooms: RoomJson[] };
    assert.equal(listBody1.rooms.length, 1);
    assert.equal(listBody1.rooms[0].code, code);

    // 3. Join room (case-insensitive code + idempotent re-join)
    const joinP2 = await app.request(`/api/v1/rooms/${code.toLowerCase()}/join`, {
      method: "POST",
      headers: { Authorization: `Bearer ${p2Auth.token}` },
    });
    assert.equal(joinP2.status, 200);

    const joinP2Again = await app.request(`/api/v1/rooms/${code}/join`, {
      method: "POST",
      headers: { Authorization: `Bearer ${p2Auth.token}` },
    });
    assert.equal(joinP2Again.status, 200);
    const afterIdempotentJoin = (await joinP2Again.json()) as RoomJson;
    assert.equal(afterIdempotentJoin.players.length, 2);

    const joinP3 = await app.request(`/api/v1/rooms/${code}/join`, {
      method: "POST",
      headers: { Authorization: `Bearer ${p3Auth.token}` },
    });
    assert.equal(joinP3.status, 200);
    const afterP3Join = (await joinP3.json()) as RoomJson;
    assert.equal(afterP3Join.players.length, 3);

    // 4. Host-only chart selection
    const nonHostSelect = await app.request(`/api/v1/rooms/${code}/select`, {
      method: "POST",
      headers: { Authorization: `Bearer ${p2Auth.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({
        chart_id: "instant_bloom",
        chart_title: "一瞬花绽",
        difficulty: "Hard",
        difficulty_level: 9.0,
      }),
    });
    assert.equal(nonHostSelect.status, 403);

    const hostSelect = await app.request(`/api/v1/rooms/${code}/select`, {
      method: "POST",
      headers: { Authorization: `Bearer ${hostAuth.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({
        chart_id: "instant_bloom",
        chart_title: "一瞬花绽",
        difficulty: "Hard",
        difficulty_level: 9.0,
        chart_hash: "hash_ib_hard",
      }),
    });
    assert.equal(hostSelect.status, 200);
    const selectedRoom = (await hostSelect.json()) as RoomJson;
    assert.equal(selectedRoom.chart_id, "instant_bloom");
    assert.equal(selectedRoom.chart_title, "一瞬花绽");
    assert.equal(selectedRoom.difficulty_level, 9.0);
    assert.equal(selectedRoom.status, "waiting");

    // 5. Ready up & host starts match
    const rdyP2 = await app.request(`/api/v1/rooms/${code}/ready`, {
      method: "POST",
      headers: { Authorization: `Bearer ${p2Auth.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({ ready: true }),
    });
    assert.equal(rdyP2.status, 200);

    const rdyP3 = await app.request(`/api/v1/rooms/${code}/ready`, {
      method: "POST",
      headers: { Authorization: `Bearer ${p3Auth.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({ ready: true }),
    });
    assert.equal(rdyP3.status, 200);

    const startRes = await app.request(`/api/v1/rooms/${code}/ready`, {
      method: "POST",
      headers: { Authorization: `Bearer ${hostAuth.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({ ready: true, start_match: true }),
    });
    assert.equal(startRes.status, 200);
    const startedRoom = (await startRes.json()) as RoomJson;
    assert.equal(startedRoom.status, "playing");
    assert.ok(startedRoom.started_at > 0);

    // 6. Live progress validation & podium ranking (score DESC, accuracy DESC, updated_at ASC)
    const invalidProg = await app.request(`/api/v1/rooms/${code}/progress`, {
      method: "POST",
      headers: { Authorization: `Bearer ${hostAuth.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({ score: 1000001, accuracy: 100.0, combo: 10, max_combo: 10, grade: "SS", finished: false }),
    });
    assert.equal(invalidProg.status, 422);

    // RivalRin finishes with 992,000 (99.50%)
    const progP2 = await app.request(`/api/v1/rooms/${code}/progress`, {
      method: "POST",
      headers: { Authorization: `Bearer ${p2Auth.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({ score: 992000, accuracy: 99.5, combo: 310, max_combo: 310, grade: "S", finished: true }),
    });
    assert.equal(progP2.status, 200);
    assert.equal(((await progP2.json()) as RoomJson).status, "playing");

    // ArenaHost finishes with 985,000 (98.90%) — tied score with PetalMiku but higher accuracy
    const progHost = await app.request(`/api/v1/rooms/${code}/progress`, {
      method: "POST",
      headers: { Authorization: `Bearer ${hostAuth.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({ score: 985000, accuracy: 98.9, combo: 280, max_combo: 295, grade: "S", finished: true }),
    });
    assert.equal(progHost.status, 200);
    assert.equal(((await progHost.json()) as RoomJson).status, "playing");

    // PetalMiku finishes last with 985,000 (97.40%) -> all finished => room transitions to 'finished'
    const progP3 = await app.request(`/api/v1/rooms/${code}/progress`, {
      method: "POST",
      headers: { Authorization: `Bearer ${p3Auth.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({ score: 985000, accuracy: 97.4, combo: 240, max_combo: 260, grade: "S", finished: true }),
    });
    assert.equal(progP3.status, 200);
    const finishedRoom = (await progP3.json()) as RoomJson;
    assert.equal(finishedRoom.status, "finished");

    const stateRes = await app.request(`/api/v1/rooms/${code}/state`);
    assert.equal(stateRes.status, 200);
    const podium = (await stateRes.json()) as RoomJson;
    assert.equal(podium.status, "finished");
    assert.equal(podium.players.length, 3);
    assert.deepEqual(
      podium.players.map((p) => ({ user_id: p.user_id, placement: p.placement, score: p.score })),
      [
        { user_id: p2Auth.user.id, placement: 1, score: 992000 },
        { user_id: hostAuth.user.id, placement: 2, score: 985000 },
        { user_id: p3Auth.user.id, placement: 3, score: 985000 },
      ]
    );

    // Finished rooms should not appear in open lobby listing
    const listAfterFinish = await app.request("/api/v1/rooms");
    const listAfterBody = (await listAfterFinish.json()) as { rooms: RoomJson[] };
    assert.equal(listAfterBody.rooms.length, 0);

    // 7. Host leaves -> next player promoted to host; all leave -> room deleted
    const hostLeave = await app.request(`/api/v1/rooms/${code}/leave`, {
      method: "POST",
      headers: { Authorization: `Bearer ${hostAuth.token}` },
    });
    assert.equal(hostLeave.status, 200);
    const afterHostLeave = (await hostLeave.json()) as { deleted: boolean; room: RoomJson };
    assert.equal(afterHostLeave.deleted, false);
    assert.equal(afterHostLeave.room.players.length, 2);
    assert.notEqual(afterHostLeave.room.host_id, hostAuth.user.id);
    const promoted = afterHostLeave.room.players.find((p) => p.user_id === afterHostLeave.room.host_id);
    assert.ok(promoted);
    assert.equal(promoted.is_host, true);

    await app.request(`/api/v1/rooms/${code}/leave`, {
      method: "POST",
      headers: { Authorization: `Bearer ${p2Auth.token}` },
    });
    const finalLeave = await app.request(`/api/v1/rooms/${code}/leave`, {
      method: "POST",
      headers: { Authorization: `Bearer ${p3Auth.token}` },
    });
    assert.equal(finalLeave.status, 200);
    const finalLeaveBody = (await finalLeave.json()) as { deleted: boolean; room: RoomJson | null };
    assert.equal(finalLeaveBody.deleted, true);
    assert.equal(finalLeaveBody.room, null);

    const missingState = await app.request(`/api/v1/rooms/${code}/state`);
    assert.equal(missingState.status, 404);
  } finally {
    storage.close();
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test("Sakura Online Server v2.0.0 Authoritative Sakura Rating & Updater Assets", async () => {
  const tmpDir = path.join(process.cwd(), `.sakura-v200-test-${crypto.randomUUID()}`);
  fs.mkdirSync(tmpDir, { recursive: true });
  const storage = new SqliteStorageAdapter(tmpDir);
  const app = createApp({ storage, jwtSecret: "v200-test-secret", serverVersion: "2.0.0" });

  try {
    // 1. Direct computeChartRating curve & bonus verification across all brackets
    assert.equal(computeChartRating(0, 100, true, true, 50), 0);
    assert.equal(computeChartRating(-2.5, 99.9, true, false, 10), 0);
    assert.ok(Math.abs(computeChartRating(10.0, 100.0, true, true, 40) - 12.18) < 1e-9);
    assert.ok(Math.abs(computeChartRating(10.0, 99.75, true, false, 10) - 11.83) < 1e-9);
    assert.ok(Math.abs(computeChartRating(9.0, 98.6, false, false, 0) - 10.2) < 1e-9);
    assert.ok(Math.abs(computeChartRating(9.0, 96.5, false, false, 0) - 9.5) < 1e-9);
    assert.ok(Math.abs(computeChartRating(8.0, 92.5, false, false, 0) - 7.5) < 1e-9);
    assert.ok(Math.abs(computeChartRating(10.0, 45.0, false, false, 0) - 2.25) < 1e-9);
    assert.equal(computeChartRating(0.5, 80.0, false, false, 0), 0);

    // 2. /api/v1/version dual-artifact + SHA256SUMS URLs & GitHub-compatible assets array
    const verRes = await app.request("/api/v1/version");
    assert.equal(verRes.status, 200);
    const verJson = (await verRes.json()) as {
      tag_name: string;
      latest_version: string;
      download_url: string;
      portable_zip_url: string;
      installer_exe_url: string;
      sha256_sums_url: string;
      assets: Array<{ name: string; browser_download_url: string }>;
    };
    assert.equal(verJson.tag_name, "v2.0.0");
    assert.equal(verJson.latest_version, "v2.0.0");
    assert.match(verJson.installer_exe_url, /Sakura-v2\.0\.0-win64-setup\.exe$/);
    assert.equal(verJson.download_url, verJson.installer_exe_url);
    assert.match(verJson.portable_zip_url, /Sakura-v2\.0\.0-win64\.zip$/);
    assert.match(verJson.sha256_sums_url, /Sakura-v2\.0\.0-SHA256SUMS\.txt$/);
    assert.equal(verJson.assets.length, 3);
    assert.deepEqual(
      verJson.assets.map((a) => a.name),
      [
        "Sakura-v2.0.0-win64-setup.exe",
        "Sakura-v2.0.0-win64.zip",
        "Sakura-v2.0.0-SHA256SUMS.txt",
      ]
    );
    assert.equal(verJson.assets[0].browser_download_url, verJson.installer_exe_url);
    assert.equal(verJson.assets[1].browser_download_url, verJson.portable_zip_url);
    assert.equal(verJson.assets[2].browser_download_url, verJson.sha256_sums_url);

    // 3. Guest & Register initialize sakura_rating to 0
    const guestRes = await app.request("/api/v1/auth/guest", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ nickname: "BudGuest" }),
    });
    assert.equal(guestRes.status, 201);
    const guestJson = (await guestRes.json()) as { token: string; user: { sakura_rating: number } };
    assert.equal(guestJson.user.sakura_rating, 0);

    const regRes = await app.request("/api/v1/auth/register", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ username: "SakuraMaster", password: "sakura123456" }),
    });
    assert.equal(regRes.status, 201);
    const regJson = (await regRes.json()) as { token: string; user: { id: string; sakura_rating: number } };
    assert.equal(regJson.user.sakura_rating, 0);

    // 4. Cloud-synced scores contribute to B30 and fallback rawR10 = b30Avg when recent scores is empty
    const syncRes = await app.request("/api/v1/sync/push", {
      method: "POST",
      headers: { Authorization: `Bearer ${regJson.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({
        scores: [
          {
            chart_id: "starry_sky",
            chart_title: "繁星",
            chart_hash: "hash_ss_ex",
            difficulty: "Expert",
            difficulty_level: 10.0,
            score: 1000000,
            accuracy: 100.0,
            max_combo: 500,
            grade: "SS",
            perfect_count: 500,
            great_count: 0,
            good_count: 0,
            bad_count: 0,
            miss_count: 0,
            is_full_combo: true,
            is_all_perfect: true,
            played_at: 1700100000,
          },
          {
            chart_id: "sakura_breath",
            chart_title: "樱落呼吸",
            chart_hash: "hash_sb_hd",
            difficulty: "Hard",
            difficulty_level: 8.0,
            score: 980000,
            accuracy: 98.0,
            max_combo: 320,
            grade: "S",
            perfect_count: 310,
            great_count: 10,
            good_count: 0,
            bad_count: 0,
            miss_count: 0,
            is_full_combo: true,
            is_all_perfect: false,
            played_at: 1700100100,
          },
        ],
        achievements: [],
      }),
    });
    assert.equal(syncRes.status, 200);

    // (12.12 + 9.06) / 2 = 10.59
    const meAfterSync = await app.request("/api/v1/auth/me", {
      headers: { Authorization: `Bearer ${regJson.token}` },
    });
    assert.equal(meAfterSync.status, 200);
    const meSyncJson = (await meAfterSync.json()) as { user: { sakura_rating: number } };
    assert.equal(meSyncJson.user.sakura_rating, 10.59);

    // 5. Ranked score upgrades (sakura_breath, Hard) from 9.06 -> 10.14; B30=11.13, R10=10.14 => 10.88
    const upScoreRes = await app.request("/api/v1/scores", {
      method: "POST",
      headers: { Authorization: `Bearer ${regJson.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({
        chart_id: "sakura_breath",
        chart_title: "樱落呼吸",
        chart_hash: "hash_sb_hd",
        difficulty: "Hard",
        difficulty_level: 8.0,
        score: 1000000,
        accuracy: 100.0,
        max_combo: 320,
        grade: "SS",
        perfect_count: 320,
        great_count: 0,
        good_count: 0,
        bad_count: 0,
        miss_count: 0,
        total_judgments: 320,
        synergy_count: 10,
        is_full_combo: true,
        is_all_perfect: true,
        assisted: false,
      }),
    });
    assert.equal(upScoreRes.status, 201);
    const upScoreJson = (await upScoreRes.json()) as { sakura_rating: number };
    assert.equal(upScoreJson.sakura_rating, 10.88);

    // 6. Anti-degradation floor: 10 low-accuracy plays on starry_sky do not lower B30 (11.13)
    // and floor R10 at b30Avg * 0.85 = 9.4605 => Math.round((0.75 * 11.13 + 0.25 * 9.4605) * 100) / 100 = 10.71
    for (let i = 0; i < 10; i++) {
      const lowRes = await app.request("/api/v1/scores", {
        method: "POST",
        headers: { Authorization: `Bearer ${regJson.token}`, "Content-Type": "application/json" },
        body: JSON.stringify({
          chart_id: "starry_sky",
          chart_title: "繁星",
          chart_hash: "hash_ss_ex",
          difficulty: "Expert",
          difficulty_level: 10.0,
          score: 450000,
          accuracy: 45.0,
          max_combo: 40,
          grade: "D",
          perfect_count: 45,
          great_count: 0,
          good_count: 0,
          bad_count: 0,
          miss_count: 55,
          total_judgments: 100,
          synergy_count: 0,
          is_full_combo: false,
          is_all_perfect: false,
          assisted: false,
        }),
      });
      assert.equal(lowRes.status, 201);
    }

    const loginRes = await app.request("/api/v1/auth/login", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ username: "SakuraMaster", password: "sakura123456" }),
    });
    assert.equal(loginRes.status, 200);
    const loginJson = (await loginRes.json()) as { user: { sakura_rating: number } };
    assert.equal(loginJson.user.sakura_rating, 10.71);

    // 7. Leaderboards & Daily Challenge entries expose sakura_rating
    const lbRes = await app.request("/api/v1/leaderboards/sakura_breath?difficulty=Hard");
    assert.equal(lbRes.status, 200);
    const lbJson = (await lbRes.json()) as { entries: Array<{ username: string; sakura_rating: number }> };
    assert.equal(lbJson.entries.length, 1);
    assert.equal(lbJson.entries[0].username, "SakuraMaster");
    assert.equal(lbJson.entries[0].sakura_rating, 10.71);

    const targetDate = "2026-11-26";
    const dailySpec = computeDailyChallenge(targetDate);
    const dailySubmit = await app.request("/api/v1/daily/scores", {
      method: "POST",
      headers: { Authorization: `Bearer ${regJson.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({
        date: targetDate,
        chart_id: dailySpec.chartId,
        chart_title: dailySpec.chartTitle,
        chart_hash: "hash_daily_v200",
        difficulty: dailySpec.difficulty,
        difficulty_level: dailySpec.difficultyLevel,
        score: 990000,
        accuracy: 99.5,
        max_combo: 250,
        grade: "S",
        perfect_count: 248,
        great_count: 2,
        good_count: 0,
        bad_count: 0,
        miss_count: 0,
        total_judgments: 250,
        is_full_combo: true,
        is_all_perfect: false,
        assisted: false,
      }),
    });
    assert.equal(dailySubmit.status, 201);

    const dailyGet = await app.request(`/api/v1/daily?date=${targetDate}`);
    assert.equal(dailyGet.status, 200);
    const dailyGetJson = (await dailyGet.json()) as { entries: Array<{ sakura_rating: number }> };
    assert.equal(dailyGetJson.entries[0].sakura_rating, 10.71);

    const dailyLb = await app.request(`/api/v1/daily/leaderboard?date=${targetDate}`);
    assert.equal(dailyLb.status, 200);
    const dailyLbJson = (await dailyLb.json()) as { entries: Array<{ sakura_rating: number }> };
    assert.equal(dailyLbJson.entries[0].sakura_rating, 10.71);
  } finally {
    storage.close();
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }

  // 8. PostgresCompatibleAdapter getUserSakuraRating stub check
  const pgDir = path.join(process.cwd(), `.sakura-v200-pg-${crypto.randomUUID()}`);
  fs.mkdirSync(pgDir, { recursive: true });
  const pgAdapter = new PostgresCompatibleAdapter("postgres://localhost:5432/sakura", pgDir);
  try {
    const u = pgAdapter.registerUser("PgUser", "hash");
    assert.equal(pgAdapter.getUserSakuraRating(u.id), 0);
  } finally {
    pgAdapter.close();
    fs.rmSync(pgDir, { recursive: true, force: true });
  }
});

test("Sakura Online Server v2.1.0 Dual-Token Sessions, Rotation, Guest Upgrade & Password Change", async () => {
  const tmpDir = path.join(process.cwd(), `.sakura-v210-test-${crypto.randomUUID()}`);
  fs.mkdirSync(tmpDir, { recursive: true });
  const jwtSecret = "v210-unit-test-secret";
  let currentNowMs = Date.now();
  const storage = new SqliteStorageAdapter(tmpDir);
  const app = createApp({ storage, jwtSecret, serverVersion: "v2.1.0", nowProvider: () => currentNowMs });

  type AuthPayload = {
    ok: boolean;
    token: string;
    refresh_token: string;
    expires_at: number;
    user: {
      id: string;
      username: string;
      is_guest: boolean;
      total_pp: number;
      sakura_rating: number;
      dan_badge: string;
    };
  };

  try {
    const nowSec = Math.floor(Date.now() / 1000);

    // 1. Dual token issuance across /guest, /register, and /login + hashed session storage
    const regRes = await app.request("/api/v1/auth/register", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({
        username: "Kaguya210",
        password: "initial_pass_123",
        device_name: "Desktop-Main",
      }),
    });
    assert.equal(regRes.status, 201);
    const regData = (await regRes.json()) as AuthPayload;
    assert.equal(regData.ok, true);
    assert.equal(regData.user.is_guest, false);
    assert.ok(regData.refresh_token.length >= 40);
    assert.ok(Math.abs(regData.expires_at - (nowSec + DEFAULT_JWT_TTL_SEC)) <= 10);
    const regJwt = verifyJwt(regData.token, jwtSecret);
    assert.ok(regJwt);
    assert.equal(regJwt.exp, regData.expires_at);
    assert.equal(regJwt.guest, false);

    const rawStored = storage.db
      .prepare("SELECT refresh_token_hash, device_name, expires_at, revoked_at FROM auth_sessions WHERE user_id = ?")
      .get(regData.user.id) as {
      refresh_token_hash: string;
      device_name: string;
      expires_at: number;
      revoked_at: number | null;
    };
    assert.equal(rawStored.refresh_token_hash, hashRefreshToken(regData.refresh_token));
    assert.notEqual(rawStored.refresh_token_hash, regData.refresh_token);
    assert.equal(rawStored.device_name, "Desktop-Main");
    assert.equal(rawStored.revoked_at, null);
    assert.ok(Math.abs(Number(rawStored.expires_at) - (nowSec + REFRESH_TOKEN_TTL_SEC)) <= 10);

    const loginRes = await app.request("/api/v1/auth/login", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({
        username: "Kaguya210",
        password: "initial_pass_123",
        device_name: "Laptop-Sub",
      }),
    });
    assert.equal(loginRes.status, 200);
    const loginData = (await loginRes.json()) as AuthPayload;
    assert.ok(loginData.refresh_token.length >= 40);
    assert.notEqual(loginData.refresh_token, regData.refresh_token);
    assert.ok(Math.abs(loginData.expires_at - (nowSec + DEFAULT_JWT_TTL_SEC)) <= 10);

    // 2. /auth/refresh rotation & replay rejection (401 session_expired) + expired session rejection
    const refreshRes = await app.request("/api/v1/auth/refresh", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ refresh_token: regData.refresh_token, device_name: "Desktop-Main-v2" }),
    });
    assert.equal(refreshRes.status, 200);
    const refreshData = (await refreshRes.json()) as AuthPayload;
    assert.equal(refreshData.ok, true);
    assert.equal(refreshData.user.id, regData.user.id);
    assert.notEqual(refreshData.refresh_token, regData.refresh_token);

    // Replay of rotated refresh_token after the 60s grace window must be rejected with 401 session_expired
    currentNowMs += (REFRESH_GRACE_WINDOW_SEC + 1) * 1000;
    const replayRes = await app.request("/api/v1/auth/refresh", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ refresh_token: regData.refresh_token }),
    });
    assert.equal(replayRes.status, 401);
    const replayJson = (await replayRes.json()) as { ok: boolean; code: string; error: string };
    assert.equal(replayJson.ok, false);
    assert.equal(replayJson.code, "session_expired");

    // Expired session rejection
    const expToken = "expired_test_token_v210";
    storage.createAuthSession(regData.user.id, hashRefreshToken(expToken), nowSec - 60, "Old-PC");
    const expRes = await app.request("/api/v1/auth/refresh", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ refresh_token: expToken }),
    });
    assert.equal(expRes.status, 401);
    assert.equal(((await expRes.json()) as { code: string }).code, "session_expired");

    // 3. /auth/logout revocation & idempotency
    const logoutRes1 = await app.request("/api/v1/auth/logout", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ refresh_token: refreshData.refresh_token }),
    });
    assert.equal(logoutRes1.status, 200);
    assert.deepEqual(await logoutRes1.json(), { ok: true });

    // Idempotent second logout & empty-body logout
    const logoutRes2 = await app.request("/api/v1/auth/logout", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ refresh_token: refreshData.refresh_token }),
    });
    assert.equal(logoutRes2.status, 200);
    const logoutEmpty = await app.request("/api/v1/auth/logout", { method: "POST" });
    assert.equal(logoutEmpty.status, 200);

    const afterLogoutRefresh = await app.request("/api/v1/auth/refresh", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ refresh_token: refreshData.refresh_token }),
    });
    assert.equal(afterLogoutRefresh.status, 401);
    assert.equal(((await afterLogoutRefresh.json()) as { code: string }).code, "session_expired");

    // 4. /auth/upgrade-guest preserving user.id + scores + PP + Sakura Rating + Dan badge + daily + courses + market uploader_name + 409 conflict
    const guestRes = await app.request("/api/v1/auth/guest", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ nickname: "RisingPetal", device_name: "Guest-PC" }),
    });
    assert.equal(guestRes.status, 201);
    const guestAuth = (await guestRes.json()) as AuthPayload;
    assert.equal(guestAuth.user.is_guest, true);
    const originalGuestId = guestAuth.user.id;
    const originalGuestName = guestAuth.user.username;

    // Guest submits ranked score
    const guestScoreRes = await app.request("/api/v1/scores", {
      method: "POST",
      headers: {
        Authorization: `Bearer ${guestAuth.token}`,
        "Content-Type": "application/json",
      },
      body: JSON.stringify({
        chart_id: "instant_bloom",
        chart_title: "一瞬花绽",
        chart_hash: "hash_ib_hd_210",
        difficulty: "Hard",
        difficulty_level: 9.0,
        score: 996000,
        accuracy: 99.6,
        max_combo: 400,
        grade: "S",
        perfect_count: 398,
        great_count: 2,
        good_count: 0,
        bad_count: 0,
        miss_count: 0,
        total_judgments: 400,
        synergy_count: 8,
        is_full_combo: true,
        is_all_perfect: false,
        assisted: false,
      }),
    });
    assert.equal(guestScoreRes.status, 201);
    const guestScoreJson = (await guestScoreRes.json()) as { total_pp: number; sakura_rating: number };
    assert.ok(guestScoreJson.total_pp > 0);
    assert.ok(guestScoreJson.sakura_rating > 0);

    // Guest submits daily score
    const dailyDate = "2026-11-27";
    const dailySpec = computeDailyChallenge(dailyDate);
    const guestDailyRes = await app.request("/api/v1/daily/scores", {
      method: "POST",
      headers: {
        Authorization: `Bearer ${guestAuth.token}`,
        "Content-Type": "application/json",
      },
      body: JSON.stringify({
        date: dailyDate,
        chart_id: dailySpec.chartId,
        chart_title: dailySpec.chartTitle,
        chart_hash: "hash_daily_210",
        difficulty: dailySpec.difficulty,
        difficulty_level: dailySpec.difficultyLevel,
        score: 988000,
        accuracy: 99.2,
        max_combo: 250,
        grade: "S",
        perfect_count: 247,
        great_count: 3,
        good_count: 0,
        bad_count: 0,
        miss_count: 0,
        total_judgments: 250,
        is_full_combo: true,
        is_all_perfect: false,
        assisted: false,
      }),
    });
    assert.equal(guestDailyRes.status, 201);

    // Guest syncs Dan badge (皆传), achievements, courses, and settings
    const guestSyncRes = await app.request("/api/v1/sync/push", {
      method: "POST",
      headers: {
        Authorization: `Bearer ${guestAuth.token}`,
        "Content-Type": "application/json",
      },
      body: JSON.stringify({
        scores: [],
        achievements: [{ id: "first_ap", unlocked_at: 1700200000 }],
        course_records: [
          {
            course_id: "dan_kaiden",
            badge_text: "皆传",
            dan_rank: 11,
            total_score: 2990000,
            avg_accuracy: 99.5,
            remaining_life: 80.0,
            cleared: true,
            cleared_at: 1700200100,
          },
        ],
        settings: { note_speed: 7.2 },
        settings_updated_at: 1700200200,
      }),
    });
    assert.equal(guestSyncRes.status, 200);

    // Guest uploads a market chart and rates it
    const pkgInfo = JSON.stringify({
      id: "guest_legacy_chart",
      title: "Guest Legacy Chart",
      artist: "Sakura Artist",
      charter: "RisingPetal",
      bpm: 180,
      audio: "track.wav",
      tags: ["sakura"],
      difficulties: [{ name: "Normal", level: 5.0, chart_file: "normal.json" }],
    });
    const pkgChart = JSON.stringify({
      offset: 0,
      bpm: 180,
      keyboard_notes: [{ lane: 0, time: 500, duration: 0 }],
      mouse_notes: [],
    });
    const pkgZip = createStoreZipArchive({
      "info.json": pkgInfo,
      "normal.json": pkgChart,
      "track.wav": "RIFF____WAVEfmt ",
    });
    const chartUpRes = await app.request("/api/v1/charts", {
      method: "POST",
      headers: {
        Authorization: `Bearer ${guestAuth.token}`,
        "Content-Type": "application/octet-stream",
      },
      body: new Uint8Array(pkgZip),
    });
    assert.equal(chartUpRes.status, 201);
    const chartUpJson = (await chartUpRes.json()) as { chart: { id: string; uploader_name: string } };
    assert.equal(chartUpJson.chart.uploader_name, originalGuestName);

    const rateChartRes = await app.request("/api/v1/charts/guest_legacy_chart/rate", {
      method: "POST",
      headers: {
        Authorization: `Bearer ${guestAuth.token}`,
        "Content-Type": "application/json",
      },
      body: JSON.stringify({ rating: 5, comment: "My debut chart!" }),
    });
    assert.equal(rateChartRes.status, 200);

    const guestMeBefore = await app.request("/api/v1/auth/me", {
      headers: { Authorization: `Bearer ${guestAuth.token}` },
    });
    const preUpgradeUser = ((await guestMeBefore.json()) as { user: AuthPayload["user"] }).user;
    assert.equal(preUpgradeUser.dan_badge, "皆传");

    // Reject non-guest calling /upgrade-guest (400)
    const nonGuestUpgrade = await app.request("/api/v1/auth/upgrade-guest", {
      method: "POST",
      headers: {
        Authorization: `Bearer ${loginData.token}`,
        "Content-Type": "application/json",
      },
      body: JSON.stringify({ username: "AnotherName", password: "valid_pass_123" }),
    });
    assert.equal(nonGuestUpgrade.status, 400);

    // Reject invalid username / password (400)
    const badNameUpgrade = await app.request("/api/v1/auth/upgrade-guest", {
      method: "POST",
      headers: {
        Authorization: `Bearer ${guestAuth.token}`,
        "Content-Type": "application/json",
      },
      body: JSON.stringify({ username: "x", password: "valid_pass_123" }),
    });
    assert.equal(badNameUpgrade.status, 400);

    const badPassUpgrade = await app.request("/api/v1/auth/upgrade-guest", {
      method: "POST",
      headers: {
        Authorization: `Bearer ${guestAuth.token}`,
        "Content-Type": "application/json",
      },
      body: JSON.stringify({ username: "SakuraBloom", password: "12345" }),
    });
    assert.equal(badPassUpgrade.status, 400);

    // Reject case-insensitive username conflict (409)
    const conflictUpgrade = await app.request("/api/v1/auth/upgrade-guest", {
      method: "POST",
      headers: {
        Authorization: `Bearer ${guestAuth.token}`,
        "Content-Type": "application/json",
      },
      body: JSON.stringify({ username: "kaguya210", password: "valid_pass_123" }),
    });
    assert.equal(conflictUpgrade.status, 409);

    // Valid in-place guest upgrade (200)
    const upgradeRes = await app.request("/api/v1/auth/upgrade-guest", {
      method: "POST",
      headers: {
        Authorization: `Bearer ${guestAuth.token}`,
        "Content-Type": "application/json",
      },
      body: JSON.stringify({
        username: "SakuraBloom",
        password: "bloom_pass_210",
        refresh_token: guestAuth.refresh_token,
        device_name: "Guest-PC-Upgraded",
      }),
    });
    assert.equal(upgradeRes.status, 200);
    const upgradedAuth = (await upgradeRes.json()) as AuthPayload;
    assert.equal(upgradedAuth.ok, true);
    assert.equal(upgradedAuth.user.id, originalGuestId);
    assert.equal(upgradedAuth.user.username, "SakuraBloom");
    assert.equal(upgradedAuth.user.is_guest, false);
    assert.equal(upgradedAuth.user.total_pp, preUpgradeUser.total_pp);
    assert.equal(upgradedAuth.user.sakura_rating, preUpgradeUser.sakura_rating);
    assert.equal(upgradedAuth.user.dan_badge, "皆传");
    assert.equal(verifyJwt(upgradedAuth.token, jwtSecret)?.guest, false);

    // Verify ranked leaderboard, daily leaderboard, cloud sync, and market chart uploader_name all preserved & updated
    const lbCheck = await app.request("/api/v1/leaderboards/instant_bloom?difficulty=Hard", {
      headers: { Authorization: `Bearer ${upgradedAuth.token}` },
    });
    const lbCheckJson = (await lbCheck.json()) as {
      my_rank: number;
      entries: Array<{ user_id: string; username: string; dan_badge: string; pp: number; sakura_rating: number }>;
    };
    assert.equal(lbCheckJson.my_rank, 1);
    assert.equal(lbCheckJson.entries[0].user_id, originalGuestId);
    assert.equal(lbCheckJson.entries[0].username, "SakuraBloom");
    assert.equal(lbCheckJson.entries[0].dan_badge, "皆传");
    assert.equal(lbCheckJson.entries[0].sakura_rating, preUpgradeUser.sakura_rating);

    const dailyCheck = await app.request(`/api/v1/daily/leaderboard?date=${dailyDate}`, {
      headers: { Authorization: `Bearer ${upgradedAuth.token}` },
    });
    const dailyCheckJson = (await dailyCheck.json()) as {
      my_rank: number;
      entries: Array<{ user_id: string; username: string }>;
    };
    assert.equal(dailyCheckJson.my_rank, 1);
    assert.equal(dailyCheckJson.entries[0].user_id, originalGuestId);
    assert.equal(dailyCheckJson.entries[0].username, "SakuraBloom");

    const syncCheck = await app.request("/api/v1/sync/pull", {
      headers: { Authorization: `Bearer ${upgradedAuth.token}` },
    });
    const syncCheckJson = (await syncCheck.json()) as {
      scores: unknown[];
      achievements: Array<{ id: string }>;
      course_records: Array<{ course_id: string; badge_text: string; cleared: boolean }>;
      settings: { note_speed: number };
    };
    assert.equal(syncCheckJson.scores.length, 1);
    assert.equal(syncCheckJson.achievements.length, 1);
    assert.equal(syncCheckJson.course_records[0].badge_text, "皆传");
    assert.equal(syncCheckJson.settings.note_speed, 7.2);

    const chartCheck = await app.request("/api/v1/charts/guest_legacy_chart", {
      headers: { Authorization: `Bearer ${upgradedAuth.token}` },
    });
    const chartCheckJson = (await chartCheck.json()) as {
      chart: { uploader_id: string; uploader_name: string; my_rating: number };
      ratings: Array<{ user_id: string; username: string; rating: number }>;
    };
    assert.equal(chartCheckJson.chart.uploader_id, originalGuestId);
    assert.equal(chartCheckJson.chart.uploader_name, "SakuraBloom");
    assert.equal(chartCheckJson.chart.my_rating, 5);
    assert.equal(chartCheckJson.ratings[0].user_id, originalGuestId);
    assert.equal(chartCheckJson.ratings[0].username, "SakuraBloom");

    // 5. /auth/change-password verification, password update, cross-device session revocation, and new dual-token issuance
    const secondGuestRes = await app.request("/api/v1/auth/guest", { method: "POST" });
    const secondGuest = (await secondGuestRes.json()) as AuthPayload;
    const guestPwAttempt = await app.request("/api/v1/auth/change-password", {
      method: "POST",
      headers: {
        Authorization: `Bearer ${secondGuest.token}`,
        "Content-Type": "application/json",
      },
      body: JSON.stringify({ old_password: "", new_password: "new_secret_123" }),
    });
    assert.equal(guestPwAttempt.status, 400);

    // Create a second active session on SakuraBloom
    const bloomLogin2 = await app.request("/api/v1/auth/login", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ username: "SakuraBloom", password: "bloom_pass_210", device_name: "Tablet" }),
    });
    assert.equal(bloomLogin2.status, 200);
    const bloomSession2 = (await bloomLogin2.json()) as AuthPayload;

    // Wrong old_password -> 401
    const wrongOldPw = await app.request("/api/v1/auth/change-password", {
      method: "POST",
      headers: {
        Authorization: `Bearer ${upgradedAuth.token}`,
        "Content-Type": "application/json",
      },
      body: JSON.stringify({ old_password: "wrong_password", new_password: "sakura_new_pw_777" }),
    });
    assert.equal(wrongOldPw.status, 401);

    // Valid password change -> 200 + revokes all prior sessions + issues fresh tokens
    const changePwRes = await app.request("/api/v1/auth/change-password", {
      method: "POST",
      headers: {
        Authorization: `Bearer ${upgradedAuth.token}`,
        "Content-Type": "application/json",
      },
      body: JSON.stringify({
        old_password: "bloom_pass_210",
        new_password: "sakura_new_pw_777",
        refresh_token: upgradedAuth.refresh_token,
        device_name: "Guest-PC-Upgraded",
      }),
    });
    assert.equal(changePwRes.status, 200);
    const changedAuth = (await changePwRes.json()) as AuthPayload;
    assert.equal(changedAuth.ok, true);
    assert.equal(changedAuth.user.id, originalGuestId);
    assert.notEqual(changedAuth.refresh_token, upgradedAuth.refresh_token);

    // Old password rejected, new password accepted
    const oldPwLogin = await app.request("/api/v1/auth/login", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ username: "SakuraBloom", password: "bloom_pass_210" }),
    });
    assert.equal(oldPwLogin.status, 401);

    const newPwLogin = await app.request("/api/v1/auth/login", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ username: "SakuraBloom", password: "sakura_new_pw_777" }),
    });
    assert.equal(newPwLogin.status, 200);

    // Both prior refresh tokens are now revoked
    const priorRefresh1 = await app.request("/api/v1/auth/refresh", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ refresh_token: upgradedAuth.refresh_token }),
    });
    assert.equal(priorRefresh1.status, 401);

    const priorRefresh2 = await app.request("/api/v1/auth/refresh", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ refresh_token: bloomSession2.refresh_token }),
    });
    assert.equal(priorRefresh2.status, 401);

    // Newly issued refresh_token from /auth/change-password works
    const freshRefresh = await app.request("/api/v1/auth/refresh", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ refresh_token: changedAuth.refresh_token }),
    });
    assert.equal(freshRefresh.status, 200);
  } finally {
    storage.close();
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test("v2.2.0 ETag 304, Arena Revision Delta, 60s Reconnect, Host Handoff, Quick Chat & Market Linkage", async () => {
  const tmpDir = path.join(process.cwd(), `.sakura-v220-test-${crypto.randomUUID()}`);
  fs.mkdirSync(tmpDir, { recursive: true });
  const storage = new SqliteStorageAdapter(tmpDir);
  const app = createApp({ storage, jwtSecret: "v220-unit-test-secret", serverVersion: "v2.2.0" });

  type AuthResp = {
    token: string;
    user: { id: string; username: string };
  };

  type ArenaRoomPayload = {
    ok: boolean;
    unchanged?: boolean;
    code: string;
    host_id: string;
    host_name: string;
    status: string;
    revision: number;
    chart_id: string;
    chart_hash: string;
    market_chart_id: string;
    package_size: number;
    players: Array<{
      user_id: string;
      username: string;
      is_host: boolean;
      ready: boolean;
      finished: boolean;
      connected: boolean;
      last_seen_at: number;
      score: number;
      accuracy: number;
      combo: number;
      max_combo: number;
      grade: string;
      placement: number;
    }>;
    messages: Array<{
      id: number;
      user_id: string;
      username: string;
      phrase_id: number;
      text: string;
      sent_at: number;
    }>;
    room: ArenaRoomPayload;
  };

  try {
    // Register 3 players + 1 outsider
    const mkUser = async (username: string): Promise<AuthResp> => {
      const res = await app.request("/api/v1/auth/register", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ username, password: "sakura_v220_pw" }),
      });
      assert.equal(res.status, 201);
      return (await res.json()) as AuthResp;
    };

    const p1 = await mkUser("HostYuki");
    const p2 = await mkUser("RivalSora");
    const p3 = await mkUser("GuestHana");
    const outsider = await mkUser("LateVisitor");

    // Publish a market chart for ETag & Arena auto-linkage verification
    const pkgZip = createStoreZipArchive({
      "info.json": JSON.stringify({
        id: "sakura_echoes",
        title: "Sakura Echoes",
        artist: "Petal Ensemble",
        charter: "HostYuki",
        bpm: 185,
        audio: "track.wav",
        tags: ["arena", "v220"],
        difficulties: [{ name: "Hard", level: 8.5, chart_file: "hard.json" }],
      }),
      "hard.json": JSON.stringify({
        offset: 0,
        bpm: 185,
        keyboard_notes: [
          { lane: 0, time: 400, duration: 0 },
          { lane: 3, time: 800, duration: 0 },
        ],
        mouse_notes: [],
      }),
      "track.wav": "RIFF____WAVEfmt ",
    });

    const pubRes = await app.request("/api/v1/charts", {
      method: "POST",
      headers: {
        Authorization: `Bearer ${p1.token}`,
        "Content-Type": "application/octet-stream",
      },
      body: new Uint8Array(pkgZip),
    });
    assert.equal(pubRes.status, 201);
    const pubChart = ((await pubRes.json()) as { chart: { id: string; content_hash: string; package_sha256: string; package_size: number } }).chart;
    assert.equal(pubChart.id, "sakura_echoes");
    assert.equal(pubChart.package_size, pkgZip.length);

    // Seed ranked & daily scores
    const submitRanked = await app.request("/api/v1/scores", {
      method: "POST",
      headers: { Authorization: `Bearer ${p1.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({
        chart_id: "sakura_echoes",
        chart_title: "Sakura Echoes",
        chart_hash: pubChart.content_hash,
        difficulty: "Hard",
        difficulty_level: 8.5,
        score: 982000,
        accuracy: 98.8,
        max_combo: 200,
        grade: "S",
        perfect_count: 196,
        great_count: 4,
        good_count: 0,
        bad_count: 0,
        miss_count: 0,
        total_judgments: 200,
        assisted: false,
      }),
    });
    assert.equal(submitRanked.status, 201);

    const dailyDate = "2026-11-27";
    const dailySpec = computeDailyChallenge(dailyDate);
    const submitDaily = await app.request("/api/v1/daily/scores", {
      method: "POST",
      headers: { Authorization: `Bearer ${p1.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({
        date: dailyDate,
        chart_id: dailySpec.chartId,
        chart_title: dailySpec.chartTitle,
        chart_hash: "daily_hash_v220",
        difficulty: dailySpec.difficulty,
        difficulty_level: dailySpec.difficultyLevel,
        score: 975000,
        accuracy: 98.2,
        max_combo: 180,
        grade: "S",
        perfect_count: 175,
        great_count: 5,
        good_count: 0,
        bad_count: 0,
        miss_count: 0,
        total_judgments: 180,
        assisted: false,
      }),
    });
    assert.equal(submitDaily.status, 201);

    // 1. Verify ETag & 304 Not Modified on all 4 endpoints (exact, weak W/, comma-separated list, mismatch, mutation)
    const etagPaths = [
      "/api/v1/leaderboards/sakura_echoes?difficulty=Hard",
      `/api/v1/daily?date=${dailyDate}`,
      `/api/v1/daily/leaderboard?date=${dailyDate}`,
      "/api/v1/charts?q=Sakura",
    ];
    const initialEtags = new Map<string, string>();
    for (const urlPath of etagPaths) {
      const r200 = await app.request(urlPath);
      assert.equal(r200.status, 200);
      const etag = r200.headers.get("ETag");
      assert.ok(etag && /^"[0-9a-f]+"$/.test(etag), `Expected quoted hex ETag on ${urlPath}, got ${etag}`);
      initialEtags.set(urlPath, etag);
      const bodyJson = (await r200.json()) as { ok: boolean };
      assert.equal(bodyJson.ok, true);

      // Exact match -> 304 empty body
      const r304Exact = await app.request(urlPath, { headers: { "If-None-Match": etag } });
      assert.equal(r304Exact.status, 304);
      assert.equal(r304Exact.headers.get("ETag"), etag);
      assert.equal(await r304Exact.text(), "");

      // Weak W/ match -> 304 empty body
      const r304Weak = await app.request(urlPath, { headers: { "If-None-Match": `W/${etag}` } });
      assert.equal(r304Weak.status, 304);
      assert.equal(r304Weak.headers.get("ETag"), etag);
      assert.equal(await r304Weak.text(), "");

      // Comma-separated list -> 304 empty body
      const r304List = await app.request(urlPath, {
        headers: { "If-None-Match": `"stale_tag_1", W/${etag}, "other_tag_2"` },
      });
      assert.equal(r304List.status, 304);
      assert.equal(await r304List.text(), "");

      // Non-matching tag -> 200 with payload
      const rMismatch = await app.request(urlPath, { headers: { "If-None-Match": '"deadbeef0000"' } });
      assert.equal(rMismatch.status, 200);
    }

    // Mutate leaderboard, daily, and market chart -> ETag must rotate and return 200
    await app.request("/api/v1/scores", {
      method: "POST",
      headers: { Authorization: `Bearer ${p2.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({
        chart_id: "sakura_echoes",
        chart_title: "Sakura Echoes",
        chart_hash: pubChart.content_hash,
        difficulty: "Hard",
        difficulty_level: 8.5,
        score: 996000,
        accuracy: 99.6,
        max_combo: 200,
        grade: "S",
        perfect_count: 199,
        great_count: 1,
        good_count: 0,
        bad_count: 0,
        miss_count: 0,
        total_judgments: 200,
        assisted: false,
      }),
    });
    await app.request("/api/v1/daily/scores", {
      method: "POST",
      headers: { Authorization: `Bearer ${p2.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({
        date: dailyDate,
        chart_id: dailySpec.chartId,
        chart_title: dailySpec.chartTitle,
        chart_hash: "daily_hash_v220",
        difficulty: dailySpec.difficulty,
        difficulty_level: dailySpec.difficultyLevel,
        score: 991000,
        accuracy: 99.4,
        max_combo: 180,
        grade: "S",
        perfect_count: 179,
        great_count: 1,
        good_count: 0,
        bad_count: 0,
        miss_count: 0,
        total_judgments: 180,
        assisted: false,
      }),
    });
    await app.request("/api/v1/charts/sakura_echoes/rate", {
      method: "POST",
      headers: { Authorization: `Bearer ${p2.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({ rating: 5, comment: "Arena ready!" }),
    });

    for (const urlPath of etagPaths) {
      const prevEtag = initialEtags.get(urlPath)!;
      const rChanged = await app.request(urlPath, { headers: { "If-None-Match": prevEtag } });
      assert.equal(rChanged.status, 200);
      assert.notEqual(rChanged.headers.get("ETag"), prevEtag);
    }

    // 2. Market chart auto-linkage on room create & select + initial revision=1
    const createRes = await app.request("/api/v1/rooms?now=2000", {
      method: "POST",
      headers: { Authorization: `Bearer ${p1.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({
        name: "Sakura v2.2 Arena",
        chart_id: "custom_local_folder_id",
        chart_title: "Sakura Echoes",
        difficulty: "Hard",
        difficulty_level: 8.5,
        chart_hash: pubChart.content_hash,
      }),
    });
    assert.equal(createRes.status, 201);
    const created = (await createRes.json()) as ArenaRoomPayload;
    const code = created.code;
    assert.equal(created.revision, 1);
    assert.equal(created.market_chart_id, "sakura_echoes");
    assert.equal(created.package_size, pkgZip.length);
    assert.deepEqual(created.messages, []);
    assert.equal(created.players[0].connected, true);
    assert.equal(created.players[0].last_seen_at, 2000);

    // Auto-link by chart_id slug when chart_hash is omitted
    const selSlugRes = await app.request(`/api/v1/rooms/${code}/select?now=2001`, {
      method: "POST",
      headers: { Authorization: `Bearer ${p1.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({
        chart_id: "sakura_echoes",
        chart_title: "Sakura Echoes",
        difficulty: "Hard",
        difficulty_level: 8.5,
      }),
    });
    assert.equal(selSlugRes.status, 200);
    const selSlug = (await selSlugRes.json()) as ArenaRoomPayload;
    assert.equal(selSlug.revision, 2);
    assert.equal(selSlug.market_chart_id, "sakura_echoes");
    assert.equal(selSlug.package_size, pkgZip.length);

    // Unlisted custom chart clears market_chart_id & package_size
    const selUnlistedRes = await app.request(`/api/v1/rooms/${code}/select?now=2002`, {
      method: "POST",
      headers: { Authorization: `Bearer ${p1.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({
        chart_id: "private_wip_chart",
        chart_title: "Private WIP",
        difficulty: "Hard",
        difficulty_level: 9.0,
        chart_hash: "nonexistent_hash_999",
      }),
    });
    assert.equal(selUnlistedRes.status, 200);
    const selUnlisted = (await selUnlistedRes.json()) as ArenaRoomPayload;
    assert.equal(selUnlisted.revision, 3);
    assert.equal(selUnlisted.market_chart_id, "");
    assert.equal(selUnlisted.package_size, 0);

    // Explicit market_chart_id linkage
    const selExplicitRes = await app.request(`/api/v1/rooms/${code}/select?now=2003`, {
      method: "POST",
      headers: { Authorization: `Bearer ${p1.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({
        chart_id: "sakura_echoes",
        chart_title: "Sakura Echoes",
        difficulty: "Hard",
        difficulty_level: 8.5,
        market_chart_id: "sakura_echoes",
      }),
    });
    assert.equal(selExplicitRes.status, 200);
    const selExplicit = (await selExplicitRes.json()) as ArenaRoomPayload;
    assert.equal(selExplicit.revision, 4);
    assert.equal(selExplicit.market_chart_id, "sakura_echoes");
    assert.equal(selExplicit.package_size, pkgZip.length);

    // 3. Incremental state polling on both GET /api/v1/rooms/:code and GET /api/v1/rooms/:code/state
    const pollDirectUnchanged = await app.request(`/api/v1/rooms/${code}?since_revision=4&now=2004`, {
      headers: { Authorization: `Bearer ${p1.token}` },
    });
    assert.equal(pollDirectUnchanged.status, 200);
    assert.deepEqual(await pollDirectUnchanged.json(), { ok: true, unchanged: true, revision: 4 });

    const pollAliasUnchanged = await app.request(`/api/v1/rooms/${code}/state?since_revision=4&now=2005`, {
      headers: { Authorization: `Bearer ${p1.token}` },
    });
    assert.equal(pollAliasUnchanged.status, 200);
    assert.deepEqual(await pollAliasUnchanged.json(), { ok: true, unchanged: true, revision: 4 });

    const pollStale = await app.request(`/api/v1/rooms/${code}?since_revision=3&now=2005`);
    assert.equal(pollStale.status, 200);
    const pollStaleJson = (await pollStale.json()) as ArenaRoomPayload;
    assert.equal(pollStaleJson.unchanged, undefined);
    assert.equal(pollStaleJson.revision, 4);
    assert.equal(pollStaleJson.players[0].last_seen_at, 2005);

    // 4. Join players & test Quick Chat phrases, auth, 1500ms cooldown, and 16-message ring buffer
    const j2 = await app.request(`/api/v1/rooms/${code}/join?now=2006`, {
      method: "POST",
      headers: { Authorization: `Bearer ${p2.token}` },
    });
    assert.equal(j2.status, 200);
    assert.equal(((await j2.json()) as ArenaRoomPayload).revision, 5);

    const j3 = await app.request(`/api/v1/rooms/${code}/join?now=2007`, {
      method: "POST",
      headers: { Authorization: `Bearer ${p3.token}` },
    });
    assert.equal(j3.status, 200);
    assert.equal(((await j3.json()) as ArenaRoomPayload).revision, 6);

    // Auth & validation checks on /chat
    const chatNoAuth = await app.request(`/api/v1/rooms/${code}/chat`, {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ phrase_id: 0 }),
    });
    assert.equal(chatNoAuth.status, 401);

    const chatNonMember = await app.request(`/api/v1/rooms/${code}/chat?now_ms=2008000`, {
      method: "POST",
      headers: { Authorization: `Bearer ${outsider.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({ phrase_id: 0 }),
    });
    assert.equal(chatNonMember.status, 403);

    for (const badId of [-1, 6, 1.5, "bad"]) {
      const badPhrase = await app.request(`/api/v1/rooms/${code}/chat?now_ms=2008000`, {
        method: "POST",
        headers: { Authorization: `Bearer ${p1.token}`, "Content-Type": "application/json" },
        body: JSON.stringify({ phrase_id: badId }),
      });
      assert.equal(badPhrase.status, 422);
    }

    const expectedPhrases = [
      "请多指教！",
      "准备好了，随时开局！",
      "稍等，正在同步房间谱面~",
      "这首定数好高，手下留情！",
      "精彩演奏！",
      "再来一局！",
    ];

    const chat1 = await app.request(`/api/v1/rooms/${code}/chat?now_ms=2008000`, {
      method: "POST",
      headers: { Authorization: `Bearer ${p1.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({ phrase_id: 0 }),
    });
    assert.equal(chat1.status, 200);
    const chat1Json = (await chat1.json()) as ArenaRoomPayload;
    assert.equal(chat1Json.room.revision, 7);
    assert.equal(chat1Json.room.messages.length, 1);
    assert.deepEqual(chat1Json.room.messages[0], {
      id: 1,
      user_id: p1.user.id,
      username: "HostYuki",
      phrase_id: 0,
      text: expectedPhrases[0],
      sent_at: 2008,
    });

    // Same user within < 1500ms -> 429 cooldown
    const chatFast = await app.request(`/api/v1/rooms/${code}/chat?now_ms=2009200`, {
      method: "POST",
      headers: { Authorization: `Bearer ${p1.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({ phrase_id: 1 }),
    });
    assert.equal(chatFast.status, 429);

    // Different user at the same timestamp -> allowed (per-user cooldown)
    const chatP2 = await app.request(`/api/v1/rooms/${code}/chat?now_ms=2009200`, {
      method: "POST",
      headers: { Authorization: `Bearer ${p2.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({ phrase_id: 2 }),
    });
    assert.equal(chatP2.status, 200);
    assert.equal(((await chatP2.json()) as ArenaRoomPayload).room.revision, 8);

    // Fill past 16 messages to verify ring buffer cap (total 18 messages sent)
    let lastChatRoom!: ArenaRoomPayload;
    for (let i = 0; i < 16; i++) {
      const phraseIdx = i % 6;
      const tsMs = 2011000 + i * 2000;
      const cRes = await app.request(`/api/v1/rooms/${code}/chat?now_ms=${tsMs}`, {
        method: "POST",
        headers: { Authorization: `Bearer ${p1.token}`, "Content-Type": "application/json" },
        body: JSON.stringify({ phrase_id: phraseIdx }),
      });
      assert.equal(cRes.status, 200);
      lastChatRoom = ((await cRes.json()) as ArenaRoomPayload).room;
      assert.equal(lastChatRoom.messages[lastChatRoom.messages.length - 1].text, expectedPhrases[phraseIdx]);
    }
    assert.equal(lastChatRoom.messages.length, 16);
    assert.equal(lastChatRoom.messages[0].id, 3);
    assert.equal(lastChatRoom.messages[15].id, 18);
    assert.equal(lastChatRoom.revision, 24);

    // 5. Heartbeat, >12s disconnect flip, 60s reconnect during 'playing', >60s eviction & host handoff
    await app.request(`/api/v1/rooms/${code}/ready?now=2050`, {
      method: "POST",
      headers: { Authorization: `Bearer ${p2.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({ ready: true }),
    });
    await app.request(`/api/v1/rooms/${code}/ready?now=2051`, {
      method: "POST",
      headers: { Authorization: `Bearer ${p3.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({ ready: true }),
    });
    const startMatchRes = await app.request(`/api/v1/rooms/${code}/ready?now=2052`, {
      method: "POST",
      headers: { Authorization: `Bearer ${p1.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({ ready: true, start_match: true }),
    });
    assert.equal(startMatchRes.status, 200);
    const startedRoom = (await startMatchRes.json()) as ArenaRoomPayload;
    assert.equal(startedRoom.status, "playing");
    assert.equal(startedRoom.revision, 27);

    // p2 reports live progress at t=2055
    const prog1 = await app.request(`/api/v1/rooms/${code}/progress?now=2055`, {
      method: "POST",
      headers: { Authorization: `Bearer ${p2.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({
        score: 610000,
        accuracy: 98.4,
        combo: 210,
        max_combo: 210,
        grade: "A",
        finished: false,
      }),
    });
    assert.equal(prog1.status, 200);
    assert.equal(((await prog1.json()) as ArenaRoomPayload).revision, 28);

    // Refresh p1 & p3 heartbeats at t=2062 (within 12s), then at t=2070 p2 (silent since 2055 -> 15s > 12s) flips connected=false
    await app.request(`/api/v1/rooms/${code}?since_revision=28&now=2062`, {
      headers: { Authorization: `Bearer ${p1.token}` },
    });
    await app.request(`/api/v1/rooms/${code}?since_revision=28&now=2062`, {
      headers: { Authorization: `Bearer ${p3.token}` },
    });
    const stateAt2070Res = await app.request(`/api/v1/rooms/${code}?since_revision=28&now=2070`, {
      headers: { Authorization: `Bearer ${p1.token}` },
    });
    assert.equal(stateAt2070Res.status, 200);
    const stateAt2070 = (await stateAt2070Res.json()) as ArenaRoomPayload;
    assert.equal(stateAt2070.revision, 29);
    const p2Disc = stateAt2070.players.find((x) => x.user_id === p2.user.id)!;
    assert.equal(p2Disc.connected, false);
    assert.equal(p2Disc.ready, true);
    assert.equal(p2Disc.score, 610000);
    assert.equal(p2Disc.combo, 210);

    const p3DeltaUnchanged = await app.request(`/api/v1/rooms/${code}?since_revision=29&now=2070`, {
      headers: { Authorization: `Bearer ${p3.token}` },
    });
    assert.deepEqual(await p3DeltaUnchanged.json(), { ok: true, unchanged: true, revision: 29 });

    // Outsider cannot join a 'playing' room (409)
    const outsiderJoin = await app.request(`/api/v1/rooms/${code}/join?now=2072`, {
      method: "POST",
      headers: { Authorization: `Bearer ${outsider.token}` },
    });
    assert.equal(outsiderJoin.status, 409);

    // p2 rejoins at t=2078 (23s <= 60s) during 'playing' -> succeeds, restores connected=true & keeps score/combo!
    const rejoinRes = await app.request(`/api/v1/rooms/${code}/join?now=2078`, {
      method: "POST",
      headers: { Authorization: `Bearer ${p2.token}` },
    });
    assert.equal(rejoinRes.status, 200);
    const rejoined = (await rejoinRes.json()) as ArenaRoomPayload;
    assert.equal(rejoined.status, "playing");
    assert.equal(rejoined.revision, 30);
    const p2Back = rejoined.players.find((x) => x.user_id === p2.user.id)!;
    assert.equal(p2Back.connected, true);
    assert.equal(p2Back.last_seen_at, 2078);
    assert.equal(p2Back.score, 610000);
    assert.equal(p2Back.combo, 210);

    // Verify deterministic storage.sweepArenaHeartbeats(nowSec) & reconnect via progress report
    const sweptAt2095 = storage.sweepArenaHeartbeats(2095);
    assert.equal(sweptAt2095, 1);
    const progReconnectRes = await app.request(`/api/v1/rooms/${code}/progress?now=2100`, {
      method: "POST",
      headers: { Authorization: `Bearer ${p2.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({
        score: 880000,
        accuracy: 99.1,
        combo: 305,
        max_combo: 305,
        grade: "S",
        finished: false,
      }),
    });
    assert.equal(progReconnectRes.status, 200);
    const afterProgReconnect = (await progReconnectRes.json()) as ArenaRoomPayload;
    assert.equal(afterProgReconnect.players.find((x) => x.user_id === p2.user.id)!.connected, true);

    // Keep p3 connected at t=2130 while p1 (last seen 2070) exceeds 60s at t=2135 and p2 (last seen 2100) is >12s disconnected
    await app.request(`/api/v1/rooms/${code}?now=2130`, {
      headers: { Authorization: `Bearer ${p3.token}` },
    });
    const sweptAt2135 = storage.sweepArenaHeartbeats(2135);
    assert.equal(sweptAt2135, 1);

    const afterHostTimeoutRes = await app.request(`/api/v1/rooms/${code}?now=2135`, {
      headers: { Authorization: `Bearer ${p3.token}` },
    });
    assert.equal(afterHostTimeoutRes.status, 200);
    const afterHostTimeout = (await afterHostTimeoutRes.json()) as ArenaRoomPayload;
    assert.equal(afterHostTimeout.players.length, 2);
    assert.equal(afterHostTimeout.players.some((x) => x.user_id === p1.user.id), false);
    // Earliest remaining CONNECTED player (p3, since p2 is disconnected at t=2135) is promoted to host!
    assert.equal(afterHostTimeout.host_id, p3.user.id);
    assert.equal(afterHostTimeout.host_name, "GuestHana");
    assert.equal(afterHostTimeout.players.find((x) => x.user_id === p3.user.id)!.is_host, true);
    assert.equal(afterHostTimeout.players.find((x) => x.user_id === p2.user.id)!.connected, false);
    assert.equal(afterHostTimeout.players.find((x) => x.user_id === p2.user.id)!.is_host, false);

    // When p3 leaves via POST /leave, remaining player p2 is promoted to host even while disconnected
    const p3LeaveRes = await app.request(`/api/v1/rooms/${code}/leave?now=2136`, {
      method: "POST",
      headers: { Authorization: `Bearer ${p3.token}` },
    });
    assert.equal(p3LeaveRes.status, 200);
    const afterP3Leave = (await p3LeaveRes.json()) as ArenaRoomPayload;
    assert.equal(afterP3Leave.host_id, p2.user.id);
    assert.equal(afterP3Leave.host_name, "RivalSora");
    assert.equal(afterP3Leave.players.length, 1);
    assert.equal(afterP3Leave.players[0].is_host, true);
  } finally {
    storage.close();
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test("Sakura Online Server v2.5.0 Player Profiles, Rivals, Rival Leaderboards & Global Rating Ladder", async () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), "sakura-srv-v250-"));
  const storage = new SqliteStorageAdapter(tmpDir);
  const app = createApp({ storage, jwtSecret: "v250-test-secret", serverVersion: "v2.5.0" });

  try {
    const regUser = async (username: string) => {
      const r = await app.request("/api/v1/auth/register", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ username, password: "pass_v250_ok" }),
      });
      assert.equal(r.status, 201);
      return (await r.json()) as { token: string; user: { id: string; username: string } };
    };

    const alice = await regUser("AliceSakura");
    const bob   = await regUser("BobMoonlit");
    const carol = await regUser("CarolOutsider");
    await app.request("/api/v1/auth/guest", { method: "POST" }); // blank guest must be excluded from ladder

    const submit = async (token: string, level: number, score: number, acc: number) => {
      const r = await app.request("/api/v1/scores", {
        method: "POST",
        headers: { Authorization: `Bearer ${token}`, "Content-Type": "application/json" },
        body: JSON.stringify({
          chart_id: "sakura_sprint",
          chart_title: "樱语疾行",
          chart_hash: "hash_sprint_ex",
          difficulty: "Expert",
          difficulty_level: level,
          score,
          accuracy: acc,
          max_combo: 500,
          grade: "SS",
          perfect_count: 500,
          great_count: 0,
          good_count: 0,
          bad_count: 0,
          miss_count: 0,
          total_judgments: 500,
          is_full_combo: true,
          is_all_perfect: acc >= 100,
          assisted: false,
        }),
      });
      assert.equal(r.status, 201);
    };

    await submit(carol.token, 13.0, 999500, 99.95); // global #1
    await submit(bob.token,   13.0, 992000, 99.40); // global #2
    await submit(alice.token, 13.0, 980000, 98.50); // global #3

    // Update Alice bio & featured_title + length validation
    const tooLongTitle = await app.request("/api/v1/users/me/profile", {
      method: "PATCH",
      headers: { Authorization: `Bearer ${alice.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({ featured_title: "X".repeat(40) }),
    });
    assert.equal(tooLongTitle.status, 400);

    const patchRes = await app.request("/api/v1/users/me/profile", {
      method: "PATCH",
      headers: { Authorization: `Bearer ${alice.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({ bio: "月夜与樱花共鸣", featured_title: "月夜剑心" }),
    });
    assert.equal(patchRes.status, 200);
    const patched = (await patchRes.json()) as { profile: { bio: string; featured_title: string; best_scores: unknown[] } };
    assert.equal(patched.profile.bio, "月夜与樱花共鸣");
    assert.equal(patched.profile.featured_title, "月夜剑心");
    assert.equal(patched.profile.best_scores.length, 1);

    // Self-follow rejected (400), idempotent addRival & mutual check
    const selfFollow = await app.request(`/api/v1/rivals/${alice.user.id}`, {
      method: "POST",
      headers: { Authorization: `Bearer ${alice.token}` },
    });
    assert.equal(selfFollow.status, 400);

    const addBob1 = await app.request(`/api/v1/rivals/${bob.user.id}`, {
      method: "POST",
      headers: { Authorization: `Bearer ${alice.token}` },
    });
    assert.equal(addBob1.status, 200);
    assert.equal(((await addBob1.json()) as { is_mutual: boolean }).is_mutual, false);

    // Idempotent duplicate POST + mutual follow from Bob
    const addBob2 = await app.request(`/api/v1/rivals/${bob.user.id}`, {
      method: "POST",
      headers: { Authorization: `Bearer ${alice.token}` },
    });
    assert.equal(addBob2.status, 200);
    const mutualRes = await app.request(`/api/v1/rivals/${alice.user.id}`, {
      method: "POST",
      headers: { Authorization: `Bearer ${bob.token}` },
    });
    assert.equal(mutualRes.status, 200);
    assert.equal(((await mutualRes.json()) as { is_mutual: boolean }).is_mutual, true);

    // Rival-scoped leaderboard excludes CarolOutsider (who is global #1) and ranks Bob #1, Alice #2!
    const noAuthRivalLb = await app.request("/api/v1/leaderboards/sakura_sprint?difficulty=Expert&scope=rivals");
    assert.equal(noAuthRivalLb.status, 401);

    const rivalLbRes = await app.request("/api/v1/leaderboards/sakura_sprint?difficulty=Expert&scope=rivals", {
      headers: { Authorization: `Bearer ${alice.token}` },
    });
    assert.equal(rivalLbRes.status, 200);
    const rivalLb = (await rivalLbRes.json()) as { my_rank: number; entries: Array<{ rank: number; username: string }> };
    assert.equal(rivalLb.entries.length, 2);
    assert.equal(rivalLb.entries[0].username, "BobMoonlit");
    assert.equal(rivalLb.entries[0].rank, 1);
    assert.equal(rivalLb.entries[1].username, "AliceSakura");
    assert.equal(rivalLb.my_rank, 2);

    // Global Rating Top 100 ladder excludes 0-play guest and marks is_rival accurately
    const ladderRes = await app.request("/api/v1/rankings/rating", {
      headers: { Authorization: `Bearer ${alice.token}` },
    });
    assert.equal(ladderRes.status, 200);
    const ladder = (await ladderRes.json()) as {
      my_rank: number;
      entries: Array<{ rank: number; username: string; is_rival: boolean }>;
    };
    assert.equal(ladder.entries.length, 3);
    assert.equal(ladder.entries[0].username, "CarolOutsider");
    assert.equal(ladder.entries[0].is_rival, false);
    assert.equal(ladder.entries[1].username, "BobMoonlit");
    assert.equal(ladder.entries[1].is_rival, true);
    assert.equal(ladder.my_rank, 3);

    // Idempotent DELETE /rivals/:id
    const delRes = await app.request(`/api/v1/rivals/${bob.user.id}`, {
      method: "DELETE",
      headers: { Authorization: `Bearer ${alice.token}` },
    });
    assert.equal(delRes.status, 200);
    assert.equal(((await delRes.json()) as { rival_count: number }).rival_count, 0);
  } finally {
    storage.close();
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test("Sakura Online Server v3.0.0 Season Ranked Stages, SP Calculation, Tier Promotion & Season Leaderboard", async () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), "sakura-srv-v300-"));
  const storage = new SqliteStorageAdapter(tmpDir);
  const app = createApp({ storage, jwtSecret: "v300-test-secret", serverVersion: "v3.0.0" });

  try {
    const reg = async (username: string) => {
      const r = await app.request("/api/v1/auth/register", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ username, password: "pass_v300_ok" }),
      });
      assert.equal(r.status, 201);
      return (await r.json()) as { token: string; user: { id: string } };
    };
    const u1 = await reg("KaguraZenith");
    const u2 = await reg("MoonlitBlade");

    const curRes = await app.request("/api/v1/season/current?season_id=2026-11", {
      headers: { Authorization: `Bearer ${u1.token}` },
    });
    assert.equal(curRes.status, 200);
    const cur = (await curRes.json()) as {
      season_id: string;
      stages: Array<{ slot_index: number; slot_role: string; chart_id: string; difficulty: string; difficulty_level: number; max_stage_sp: number }>;
      my_standing: { total_sp: number; rank_tier: string };
    };
    assert.equal(cur.season_id, "2026-11");
    assert.equal(cur.stages.length, 3);
    assert.ok(cur.stages[0].difficulty_level >= 6.0 && cur.stages[0].difficulty_level <= 9.5);
    assert.ok(cur.stages[1].difficulty_level >= 9.5 && cur.stages[1].difficulty_level <= 12.5);
    assert.ok(cur.stages[2].difficulty_level >= 12.5 && cur.stages[2].difficulty_level <= 15.0);
    assert.equal(new Set(cur.stages.map((s) => s.chart_id)).size, 3);
    assert.equal(cur.my_standing.total_sp, 0);
    assert.equal(cur.my_standing.rank_tier, "青铜樱");

    const badAssisted = await app.request("/api/v1/season/submit", {
      method: "POST",
      headers: { Authorization: `Bearer ${u1.token}`, "Content-Type": "application/json" },
      body: JSON.stringify({
        season_id: "2026-11",
        chart_id: cur.stages[0].chart_id,
        difficulty: cur.stages[0].difficulty,
        score: 1000000,
        accuracy: 100,
        assisted: true,
      }),
    });
    assert.equal(badAssisted.status, 422);

    for (let i = 0; i < 3; i++) {
      const r = await app.request("/api/v1/season/submit", {
        method: "POST",
        headers: { Authorization: `Bearer ${u1.token}`, "Content-Type": "application/json" },
        body: JSON.stringify({
          season_id: "2026-11",
          chart_id: cur.stages[i].chart_id,
          difficulty: cur.stages[i].difficulty,
          score: 1000000,
          accuracy: 100.0,
          max_combo: 800,
          grade: "SS",
          is_full_combo: true,
          is_all_perfect: true,
          assisted: false,
          playback_rate: 1.0,
        }),
      });
      assert.equal(r.status, 200);
    }

    for (let i = 0; i < 2; i++) {
      const r = await app.request("/api/v1/season/submit", {
        method: "POST",
        headers: { Authorization: `Bearer ${u2.token}`, "Content-Type": "application/json" },
        body: JSON.stringify({
          season_id: "2026-11",
          chart_id: cur.stages[i].chart_id,
          difficulty: cur.stages[i].difficulty,
          score: 940000,
          accuracy: 94.0,
          max_combo: 400,
          grade: "A",
          is_full_combo: false,
          is_all_perfect: false,
          assisted: false,
          playback_rate: 1.0,
        }),
      });
      assert.equal(r.status, 200);
    }

    const lbRes = await app.request("/api/v1/season/leaderboard?season_id=2026-11", {
      headers: { Authorization: `Bearer ${u2.token}` },
    });
    assert.equal(lbRes.status, 200);
    const lb = (await lbRes.json()) as {
      my_rank: number;
      entries: Array<{ rank: number; username: string; total_sp: number; rank_tier: string; stage_sp: [number, number, number] }>;
    };
    assert.equal(lb.entries.length, 2);
    assert.equal(lb.entries[0].username, "KaguraZenith");
    assert.equal(lb.entries[0].total_sp, 3500);
    assert.equal(lb.entries[0].rank_tier, "极星神乐");
    assert.deepEqual(lb.entries[0].stage_sp, [1000, 1150, 1350]);
    assert.equal(lb.my_rank, 2);
  } finally {
    storage.close();
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test("Sakura Online Server v3.1.0 Auth Session Migration, 60s Refresh Grace Window, Hard Revocation & Persistent JWT Secret", async () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), "sakura-srv-v310-"));
  const jwtSecret = "v310-grace-unit-test-secret";
  let nowMs = Date.now();

  // 1. Pre-seed legacy v2.1.0 auth_sessions table without grace_until / successor_token_hash
  const legacyToken = "legacy_pre_v310_refresh_token_001";
  const legacyUserId = crypto.randomUUID();
  {
    const legacyDb = new DatabaseSync(path.join(tmpDir, "online.db"));
    const initSec = Math.floor(nowMs / 1000);
    legacyDb.exec(`
      CREATE TABLE users (
        id TEXT PRIMARY KEY,
        username TEXT NOT NULL UNIQUE COLLATE NOCASE,
        password_hash TEXT NOT NULL,
        is_guest INTEGER NOT NULL DEFAULT 0,
        dan_badge TEXT NOT NULL DEFAULT '',
        created_at INTEGER NOT NULL
      );
      CREATE TABLE auth_sessions (
        id TEXT PRIMARY KEY,
        user_id TEXT NOT NULL,
        refresh_token_hash TEXT NOT NULL UNIQUE,
        device_name TEXT NOT NULL DEFAULT '',
        created_at INTEGER NOT NULL,
        expires_at INTEGER NOT NULL,
        revoked_at INTEGER DEFAULT NULL,
        FOREIGN KEY(user_id) REFERENCES users(id) ON DELETE CASCADE
      );
    `);
    legacyDb
      .prepare("INSERT INTO users (id, username, password_hash, is_guest, dan_badge, created_at) VALUES (?, 'LegacyMigrated', '', 1, '', ?)")
      .run(legacyUserId, initSec);
    legacyDb
      .prepare(
        "INSERT INTO auth_sessions (id, user_id, refresh_token_hash, device_name, created_at, expires_at, revoked_at) VALUES (?, ?, ?, 'Legacy-PC', ?, ?, NULL)"
      )
      .run(crypto.randomUUID(), legacyUserId, hashRefreshToken(legacyToken), initSec, initSec + REFRESH_TOKEN_TTL_SEC);
    legacyDb.close();
  }

  // Open twice to verify idempotent PRAGMA migration
  const firstOpen = new SqliteStorageAdapter(tmpDir);
  firstOpen.close();

  const storage = new SqliteStorageAdapter(tmpDir);
  const app = createApp({
    storage,
    jwtSecret,
    serverVersion: "v3.1.0",
    nowProvider: () => nowMs,
  });

  type AuthPayload = {
    ok: boolean;
    token: string;
    refresh_token: string;
    expires_at: number;
    user: { id: string; username: string; is_guest: boolean };
  };

  const postRefresh = (rt: string, deviceName?: string) =>
    app.request("/api/v1/auth/refresh", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify(deviceName ? { refresh_token: rt, device_name: deviceName } : { refresh_token: rt }),
    });

  try {
    const cols = storage.db.prepare("PRAGMA table_info(auth_sessions)").all() as Array<{ name: string }>;
    const colNames = new Set(cols.map((c) => c.name));
    assert.equal(colNames.has("grace_until"), true);
    assert.equal(colNames.has("successor_token_hash"), true);

    // Migrated legacy session rotates cleanly
    const migRes = await postRefresh(legacyToken, "Migrated-PC");
    assert.equal(migRes.status, 200);
    const migData = (await migRes.json()) as AuthPayload;
    assert.equal(migData.user.id, legacyUserId);
    assert.ok(verifyJwt(migData.token, jwtSecret));

    // (a) Normal refresh rotation
    const regRes = await app.request("/api/v1/auth/register", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ username: "GraceKaguya", password: "sakura_v310_pass", device_name: "Main-Rig" }),
    });
    assert.equal(regRes.status, 201);
    const regAuth = (await regRes.json()) as AuthPayload;
    const rt0 = regAuth.refresh_token;

    nowMs += 10_000;
    const rotateAtSec = Math.floor(nowMs / 1000);
    const expectedGraceCeiling = rotateAtSec + REFRESH_GRACE_WINDOW_SEC;

    const rot1Res = await postRefresh(rt0, "Main-Rig");
    assert.equal(rot1Res.status, 200);
    const rot1 = (await rot1Res.json()) as AuthPayload;
    const rt1 = rot1.refresh_token;
    assert.notEqual(rt1, rt0);
    assert.equal(verifyJwt(rot1.token, jwtSecret)?.sub, regAuth.user.id);

    const row0AfterRot1 = storage.db
      .prepare("SELECT revoked_at, grace_until, successor_token_hash FROM auth_sessions WHERE refresh_token_hash = ?")
      .get(hashRefreshToken(rt0)) as { revoked_at: number; grace_until: number; successor_token_hash: string };
    assert.equal(Number(row0AfterRot1.revoked_at), rotateAtSec);
    assert.equal(Number(row0AfterRot1.grace_until), expectedGraceCeiling);
    assert.equal(row0AfterRot1.successor_token_hash, hashRefreshToken(rt1));

    // (b) Concurrent/retried old refresh token within 60s grace window (2 retries in a row + multi-hop + ceiling preservation)
    nowMs += 15_000; // +15s since first rotation (45s remaining in grace window)
    const retry1Res = await postRefresh(rt0, "Main-Rig-Retry1");
    assert.equal(retry1Res.status, 200);
    const retry1 = (await retry1Res.json()) as AuthPayload;
    const rt2 = retry1.refresh_token;
    assert.notEqual(rt2, rt0);
    assert.notEqual(rt2, rt1);
    assert.equal(verifyJwt(retry1.token, jwtSecret)?.sub, regAuth.user.id);

    const meCheck = await app.request("/api/v1/auth/me", {
      headers: { Authorization: `Bearer ${retry1.token}` },
    });
    assert.equal(meCheck.status, 200);

    nowMs += 20_000; // +35s since first rotation (25s remaining in grace window) -> 2nd consecutive retry of rt0
    const retry2Res = await postRefresh(rt0, "Main-Rig-Retry2");
    assert.equal(retry2Res.status, 200);
    const retry2 = (await retry2Res.json()) as AuthPayload;
    const rt3 = retry2.refresh_token;
    assert.notEqual(rt3, rt2);
    assert.equal(verifyJwt(retry2.token, jwtSecret)?.sub, regAuth.user.id);

    // Multi-hop check: intermediate rt1 (whose client got rot1 late) also succeeds within original grace ceiling
    nowMs += 10_000; // +45s since first rotation
    const hopRes = await postRefresh(rt1);
    assert.equal(hopRes.status, 200);
    const hopAuth = (await hopRes.json()) as AuthPayload;
    const rt4 = hopAuth.refresh_token;
    assert.notEqual(rt4, rt3);
    assert.equal(verifyJwt(hopAuth.token, jwtSecret)?.sub, regAuth.user.id);

    // Concurrent Promise.all refresh calls on the active token both succeed
    const [concA, concB] = await Promise.all([postRefresh(rt4), postRefresh(rt4)]);
    assert.equal(concA.status, 200);
    assert.equal(concB.status, 200);
    const concBAuth = (await concB.json()) as AuthPayload;
    assert.ok(verifyJwt(concBAuth.token, jwtSecret));

    // Verify original grace_until ceiling on rt0 & rt1 was NEVER extended past expectedGraceCeiling
    const row0AfterRetries = storage.db
      .prepare("SELECT grace_until FROM auth_sessions WHERE refresh_token_hash = ?")
      .get(hashRefreshToken(rt0)) as { grace_until: number };
    const row1AfterRetries = storage.db
      .prepare("SELECT grace_until FROM auth_sessions WHERE refresh_token_hash = ?")
      .get(hashRefreshToken(rt1)) as { grace_until: number };
    assert.equal(Number(row0AfterRetries.grace_until), expectedGraceCeiling);
    assert.equal(Number(row1AfterRetries.grace_until), expectedGraceCeiling);

    // Exact boundary (now === expectedGraceCeiling) still succeeds
    nowMs = expectedGraceCeiling * 1000;
    const boundaryRes = await postRefresh(rt0);
    assert.equal(boundaryRes.status, 200);
    const latestActiveRt = ((await boundaryRes.json()) as AuthPayload).refresh_token;

    // (c) Replay after 60s grace window expires returns 401 session_expired
    nowMs = (expectedGraceCeiling + 1) * 1000;
    const expiredGraceRes0 = await postRefresh(rt0);
    assert.equal(expiredGraceRes0.status, 401);
    const expiredGraceBody0 = (await expiredGraceRes0.json()) as { ok: boolean; code: string };
    assert.equal(expiredGraceBody0.ok, false);
    assert.equal(expiredGraceBody0.code, "session_expired");

    const expiredGraceRes1 = await postRefresh(rt1);
    assert.equal(expiredGraceRes1.status, 401);
    assert.equal(((await expiredGraceRes1.json()) as { code: string }).code, "session_expired");

    // Latest active token still rotates cleanly
    const stillValidRes = await postRefresh(latestActiveRt);
    assert.equal(stillValidRes.status, 200);

    // (d.1) Explicit /api/v1/auth/logout with descendant token immediately invalidates entire grace chain
    const loginLogout1 = (await (
      await app.request("/api/v1/auth/login", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ username: "GraceKaguya", password: "sakura_v310_pass" }),
      })
    ).json()) as AuthPayload;
    const loOld = loginLogout1.refresh_token;
    nowMs += 2_000;
    const loRot = (await (await postRefresh(loOld)).json()) as AuthPayload;
    const loNew = loRot.refresh_token;

    nowMs += 5_000; // Only 5s into 60s grace window
    const logoutDescRes = await app.request("/api/v1/auth/logout", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ refresh_token: loNew }),
    });
    assert.equal(logoutDescRes.status, 200);

    assert.equal((await postRefresh(loNew)).status, 401);
    const loOldReplay = await postRefresh(loOld);
    assert.equal(loOldReplay.status, 401);
    assert.equal(((await loOldReplay.json()) as { code: string }).code, "session_expired");

    const loOldDb = storage.db
      .prepare("SELECT grace_until, successor_token_hash FROM auth_sessions WHERE refresh_token_hash = ?")
      .get(hashRefreshToken(loOld)) as { grace_until: number | null; successor_token_hash: string | null };
    assert.equal(loOldDb.grace_until, null);
    assert.equal(loOldDb.successor_token_hash, null);

    // (d.2) Explicit /api/v1/auth/logout with rotated ancestor token also invalidates descendant immediately
    const loginLogout2 = (await (
      await app.request("/api/v1/auth/login", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ username: "GraceKaguya", password: "sakura_v310_pass" }),
      })
    ).json()) as AuthPayload;
    const ancOld = loginLogout2.refresh_token;
    nowMs += 2_000;
    const ancNew = ((await (await postRefresh(ancOld)).json()) as AuthPayload).refresh_token;
    nowMs += 3_000;
    await app.request("/api/v1/auth/logout", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ refresh_token: ancOld }),
    });
    assert.equal((await postRefresh(ancOld)).status, 401);
    assert.equal((await postRefresh(ancNew)).status, 401);

    // (d.3) Explicit /api/v1/auth/change-password immediately invalidates active + grace-window tokens
    const loginForPw = (await (
      await app.request("/api/v1/auth/login", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ username: "GraceKaguya", password: "sakura_v310_pass" }),
      })
    ).json()) as AuthPayload;
    const pwOld = loginForPw.refresh_token;
    nowMs += 2_000;
    const pwRot = (await (await postRefresh(pwOld)).json()) as AuthPayload;
    const pwNew = pwRot.refresh_token;

    nowMs += 5_000; // Still well inside 60s grace window
    const chgPwRes = await app.request("/api/v1/auth/change-password", {
      method: "POST",
      headers: {
        Authorization: `Bearer ${pwRot.token}`,
        "Content-Type": "application/json",
      },
      body: JSON.stringify({
        old_password: "sakura_v310_pass",
        new_password: "sakura_v310_updated_pw",
      }),
    });
    assert.equal(chgPwRes.status, 200);
    const chgPwAuth = (await chgPwRes.json()) as AuthPayload;

    assert.equal((await postRefresh(pwOld)).status, 401);
    assert.equal((await postRefresh(pwNew)).status, 401);
    assert.equal((await postRefresh(chgPwAuth.refresh_token)).status, 200);

    // (d.4) Guest upgrade immediately invalidates prior guest grace-window tokens
    const guestRes = await app.request("/api/v1/auth/guest", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ nickname: "GraceGuest" }),
    });
    const guestAuth = (await guestRes.json()) as AuthPayload;
    const gOld = guestAuth.refresh_token;
    nowMs += 2_000;
    const gRot = (await (await postRefresh(gOld)).json()) as AuthPayload;
    const gNew = gRot.refresh_token;
    nowMs += 4_000;
    const upgRes = await app.request("/api/v1/auth/upgrade-guest", {
      method: "POST",
      headers: {
        Authorization: `Bearer ${gRot.token}`,
        "Content-Type": "application/json",
      },
      body: JSON.stringify({
        username: "UpgradedGrace",
        password: "upgraded_pw_310",
        refresh_token: gNew,
      }),
    });
    assert.equal(upgRes.status, 200);
    const upgAuth = (await upgRes.json()) as AuthPayload;
    assert.equal((await postRefresh(gOld)).status, 401);
    assert.equal((await postRefresh(gNew)).status, 401);
    assert.equal((await postRefresh(upgAuth.refresh_token)).status, 200);

    // (e) Persistent SAKURA_JWT_SECRET .env resolution & deploy-systemd.sh LF / drop-in check
    const envRoot = fs.mkdtempSync(path.join(os.tmpdir(), "sakura-env-v310-"));
    try {
      const fakeSrcDir = path.join(envRoot, "app", "dist");
      const fakeDataDir = path.join(envRoot, "data");
      fs.mkdirSync(fakeSrcDir, { recursive: true });
      fs.mkdirSync(fakeDataDir, { recursive: true });

      assert.equal(resolveJwtSecret({}, fakeSrcDir), "sakura-local-dev-jwt-secret");

      fs.writeFileSync(path.join(envRoot, "app", ".env"), "PORT=233\nSAKURA_JWT_SECRET=root_env_secret_hex_64\n", "utf8");
      assert.equal(resolveJwtSecret({}, fakeSrcDir), "root_env_secret_hex_64");

      fs.writeFileSync(path.join(fakeDataDir, ".env"), "SAKURA_JWT_SECRET=data_dir_secret_hex_64\n", "utf8");
      assert.equal(
        resolveJwtSecret({ SAKURA_SERVER_DATA_DIR: fakeDataDir }, fakeSrcDir),
        "data_dir_secret_hex_64"
      );
      assert.equal(
        resolveJwtSecret({ SAKURA_JWT_SECRET: "explicit_env_secret", SAKURA_SERVER_DATA_DIR: fakeDataDir }, fakeSrcDir),
        "explicit_env_secret"
      );
    } finally {
      fs.rmSync(envRoot, { recursive: true, force: true });
    }

    const deployScriptPath = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "../deploy-systemd.sh");
    const deployContent = fs.readFileSync(deployScriptPath, "utf8").replace(/\r\n/g, "\n");
    assert.match(deployContent, /^#!\/usr\/bin\/env bash\n/);
    assert.match(deployContent, /SAKURA_JWT_SECRET=/);
    assert.match(deployContent, /sakura-online\.service\.d\/env\.conf/);
    assert.match(deployContent, /systemctl daemon-reload/);
  } finally {
    storage.close();
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test("Sakura Online Server v3.2.0 Native RFC 6455 WebSocket Hub, Ping/Pong, Throttled Live Standings & Hybrid HTTP+WS Sync", async () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), "sakura-srv-v320-"));
  const jwtSecret = "v320-ws-hub-unit-test-secret";
  const storage = new SqliteStorageAdapter(tmpDir);
  const wsHub = createArenaWsHub({ storage, jwtSecret });
  const app = createApp({
    storage,
    jwtSecret,
    serverVersion: "v3.2.0",
    wsHub,
  });

  const encodeMaskedFrame = (opcode: number, payload: Buffer, fin = true): Buffer => {
    const maskKey = crypto.randomBytes(4);
    const firstByte = (fin ? 0x80 : 0x00) | (opcode & 0x0f);
    const len = payload.length;
    let header: Buffer;
    if (len < 126) {
      header = Buffer.allocUnsafe(6);
      header[0] = firstByte;
      header[1] = 0x80 | len;
      maskKey.copy(header, 2);
    } else if (len <= 0xffff) {
      header = Buffer.allocUnsafe(8);
      header[0] = firstByte;
      header[1] = 0x80 | 126;
      header.writeUInt16BE(len, 2);
      maskKey.copy(header, 4);
    } else {
      header = Buffer.allocUnsafe(14);
      header[0] = firstByte;
      header[1] = 0x80 | 127;
      header.writeBigUInt64BE(BigInt(len), 2);
      maskKey.copy(header, 10);
    }
    const maskedPayload = Buffer.allocUnsafe(len);
    for (let i = 0; i < len; i++) {
      maskedPayload[i] = payload[i] ^ maskKey[i & 3];
    }
    return Buffer.concat([header, maskedPayload]);
  };

  const attemptUpgrade = (
    port: number,
    reqPath: string,
    headers: Record<string, string> = {}
  ): Promise<{
    statusCode: number;
    headers: http.IncomingHttpHeaders;
    socket: Duplex;
    head: Buffer;
  }> => {
    return new Promise((resolve, reject) => {
      const secKey = crypto.randomBytes(16).toString("base64");
      const req = http.request({
        host: "127.0.0.1",
        port,
        path: reqPath,
        method: "GET",
        headers: {
          Connection: "Upgrade",
          Upgrade: "websocket",
          "Sec-WebSocket-Version": "13",
          "Sec-WebSocket-Key": secKey,
          ...headers,
        },
      });
      req.on("upgrade", (res, socket, head) => {
        const expectedAccept = crypto
          .createHash("sha1")
          .update(secKey + WS_MAGIC_GUID, "utf8")
          .digest("base64");
        assert.equal(res.headers["sec-websocket-accept"], expectedAccept);
        resolve({ statusCode: res.statusCode ?? 101, headers: res.headers, socket, head });
      });
      req.on("response", (res) => {
        res.resume();
        resolve({
          statusCode: res.statusCode ?? 0,
          headers: res.headers,
          socket: res.socket,
          head: Buffer.alloc(0),
        });
      });
      req.on("error", reject);
      req.end();
    });
  };

  class TestWsClient {
    public readonly messages: Array<Record<string, unknown>> = [];
    public readonly pongs: Buffer[] = [];
    public closeCode: number | null = null;
    public closed = false;
    private rxBuf: Buffer = Buffer.alloc(0);
    private waiters: Array<{
      pred: (msg: Record<string, unknown>) => boolean;
      resolve: (msg: Record<string, unknown>) => void;
      reject: (err: Error) => void;
      timer: ReturnType<typeof setTimeout>;
    }> = [];
    private pongWaiters: Array<{
      resolve: (buf: Buffer) => void;
      timer: ReturnType<typeof setTimeout>;
    }> = [];
    private closeWaiters: Array<() => void> = [];

    constructor(public readonly socket: Duplex, initialHead: Buffer) {
      socket.on("data", (chunk: Buffer) => this.onData(chunk));
      socket.on("close", () => {
        this.closed = true;
        for (const w of this.closeWaiters.splice(0)) w();
      });
      socket.on("error", () => {
        this.closed = true;
      });
      if (initialHead.length > 0) {
        this.onData(initialHead);
      }
    }

    private onData(chunk: Buffer): void {
      this.rxBuf = this.rxBuf.length === 0 ? Buffer.from(chunk) : Buffer.concat([this.rxBuf, chunk]);
      while (this.rxBuf.length >= 2) {
        const b0 = this.rxBuf[0];
        const b1 = this.rxBuf[1];
        const opcode = b0 & 0x0f;
        assert.equal((b1 & 0x80) === 0, true, "Server-to-client frames must not be masked");
        let len = b1 & 0x7f;
        let offset = 2;
        if (len === 126) {
          if (this.rxBuf.length < 4) break;
          len = this.rxBuf.readUInt16BE(2);
          offset = 4;
        } else if (len === 127) {
          if (this.rxBuf.length < 10) break;
          len = Number(this.rxBuf.readBigUInt64BE(2));
          offset = 10;
        }
        if (this.rxBuf.length < offset + len) break;
        const payload = Buffer.from(this.rxBuf.subarray(offset, offset + len));
        this.rxBuf = Buffer.from(this.rxBuf.subarray(offset + len));

        if (opcode === 0x1) {
          const msg = JSON.parse(payload.toString("utf8")) as Record<string, unknown>;
          let matched = false;
          for (let i = 0; i < this.waiters.length; i++) {
            if (this.waiters[i].pred(msg)) {
              const [w] = this.waiters.splice(i, 1);
              clearTimeout(w.timer);
              w.resolve(msg);
              matched = true;
              break;
            }
          }
          if (!matched) {
            this.messages.push(msg);
          }
        } else if (opcode === 0x0a) {
          const w = this.pongWaiters.shift();
          if (w) {
            clearTimeout(w.timer);
            w.resolve(payload);
          } else {
            this.pongs.push(payload);
          }
        } else if (opcode === 0x8) {
          if (payload.length >= 2) {
            this.closeCode = payload.readUInt16BE(0);
          } else {
            this.closeCode = 1005;
          }
          this.closed = true;
          this.socket.destroy();
          for (const w of this.closeWaiters.splice(0)) w();
        }
      }
    }

    sendJson(obj: Record<string, unknown>): void {
      const raw = Buffer.from(JSON.stringify(obj), "utf8");
      this.socket.write(encodeMaskedFrame(0x1, raw, true));
    }

    sendRaw(buf: Buffer): void {
      this.socket.write(buf);
    }

    sendPing(payload: Buffer): void {
      this.socket.write(encodeMaskedFrame(0x9, payload, true));
    }

    waitForMessage(
      pred: (msg: Record<string, unknown>) => boolean,
      timeoutMs = 2500
    ): Promise<Record<string, unknown>> {
      for (let i = 0; i < this.messages.length; i++) {
        if (pred(this.messages[i])) {
          const [found] = this.messages.splice(i, 1);
          return Promise.resolve(found);
        }
      }
      return new Promise((resolve, reject) => {
        const timer = setTimeout(() => {
          const idx = this.waiters.findIndex((w) => w.timer === timer);
          if (idx >= 0) this.waiters.splice(idx, 1);
          reject(new Error(`Timed out waiting for WS message (${timeoutMs}ms)`));
        }, timeoutMs);
        this.waiters.push({ pred, resolve, reject, timer });
      });
    }

    waitForPong(timeoutMs = 1500): Promise<Buffer> {
      const queued = this.pongs.shift();
      if (queued) return Promise.resolve(queued);
      return new Promise((resolve, reject) => {
        const timer = setTimeout(() => reject(new Error("Timed out waiting for Pong")), timeoutMs);
        this.pongWaiters.push({ resolve, timer });
      });
    }

    waitForClose(timeoutMs = 1500): Promise<number | null> {
      if (this.closed) return Promise.resolve(this.closeCode);
      return new Promise((resolve, reject) => {
        const timer = setTimeout(() => reject(new Error("Timed out waiting for Close")), timeoutMs);
        this.closeWaiters.push(() => {
          clearTimeout(timer);
          resolve(this.closeCode);
        });
      });
    }

    close(): void {
      for (const w of this.waiters.splice(0)) clearTimeout(w.timer);
      for (const w of this.pongWaiters.splice(0)) clearTimeout(w.timer);
      if (!this.socket.destroyed) {
        try {
          this.socket.write(encodeMaskedFrame(0x8, Buffer.from([0x03, 0xe8]), true));
        } catch {}
        this.socket.destroy();
      }
    }
  }

  let port = 0;
  const server = await new Promise<ReturnType<typeof serve>>((resolve) => {
    const s = serve(
      {
        fetch: app.fetch,
        port: 0,
        hostname: "127.0.0.1",
      },
      (info) => {
        port = info.port;
        resolve(s);
      }
    );
    wsHub.attach(s);
  });

  const openWsClients: TestWsClient[] = [];
  const connectWs = async (
    token: string,
    viaQuery = false
  ): Promise<TestWsClient> => {
    const targetPath = viaQuery
      ? `/api/v1/ws?token=${encodeURIComponent(token)}`
      : "/api/v1/ws";
    const headers: Record<string, string> = viaQuery ? {} : { Authorization: `Bearer ${token}` };
    const res = await attemptUpgrade(port, targetPath, headers);
    assert.equal(res.statusCode, 101);
    const client = new TestWsClient(res.socket, res.head);
    openWsClients.push(client);
    return client;
  };

  try {
    const baseHttpUrl = `http://127.0.0.1:${port}`;

    // 1. Missing or invalid JWT upgrade -> 401 Unauthorized
    const noTokenUpgrade = await attemptUpgrade(port, "/api/v1/ws");
    assert.equal(noTokenUpgrade.statusCode, 401);
    noTokenUpgrade.socket.destroy();

    const badTokenUpgrade = await attemptUpgrade(port, "/api/v1/ws", {
      Authorization: "Bearer invalid.jwt.signature",
    });
    assert.equal(badTokenUpgrade.statusCode, 401);
    badTokenUpgrade.socket.destroy();

    // Register two players over real local HTTP
    type AuthResp = { token: string; refresh_token: string; user: { id: string; username: string } };
    const registerPlayer = async (username: string): Promise<AuthResp> => {
      const res = await fetch(`${baseHttpUrl}/api/v1/auth/register`, {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ username, password: "sakura_v320_pw" }),
      });
      assert.equal(res.status, 201);
      return (await res.json()) as AuthResp;
    };

    const host = await registerPlayer("WsHostKaguya");
    const guest = await registerPlayer("WsGuestSora");

    // 2. Valid Bearer JWT upgrade -> 101 Switching Protocols + ?token= query fallback
    const hostWs = await connectWs(host.token, false);
    const guestWs = await connectWs(guest.token, true);

    // 3. Ping -> Pong timestamp echo, control Ping/Pong, split/coalesced/fragmented frames & auth.refresh
    hostWs.sendJson({ type: "ping", client_ts_ms: 123456789 });
    const pongMsg = await hostWs.waitForMessage((m) => m.type === "pong");
    assert.equal(pongMsg.client_ts_ms, 123456789);
    assert.equal(typeof pongMsg.server_ts_ms, "number");
    assert.ok((pongMsg.server_ts_ms as number) > 0);

    const pingBytes = Buffer.from("sakura-ctrl-ping", "utf8");
    hostWs.sendPing(pingBytes);
    const ctrlPong = await hostWs.waitForPong();
    assert.deepEqual(ctrlPong, pingBytes);

    // Split single 16-bit extended frame + 2 coalesced frames + fragmented text frame
    const paddedPingFrame = encodeMaskedFrame(
      0x1,
      Buffer.from(JSON.stringify({ type: "ping", client_ts_ms: 777001, pad: "x".repeat(220) }), "utf8"),
      true
    );
    hostWs.sendRaw(paddedPingFrame.subarray(0, 5));
    await new Promise((r) => setTimeout(r, 10));
    hostWs.sendRaw(paddedPingFrame.subarray(5));
    const splitPong = await hostWs.waitForMessage(
      (m) => m.type === "pong" && m.client_ts_ms === 777001
    );
    assert.equal(splitPong.client_ts_ms, 777001);

    const coalA = encodeMaskedFrame(
      0x1,
      Buffer.from(JSON.stringify({ type: "ping", client_ts_ms: 888001 }), "utf8"),
      true
    );
    const coalB = encodeMaskedFrame(
      0x1,
      Buffer.from(JSON.stringify({ type: "ping", client_ts_ms: 888002 }), "utf8"),
      true
    );
    hostWs.sendRaw(Buffer.concat([coalA, coalB]));
    const [coalPong1, coalPong2] = await Promise.all([
      hostWs.waitForMessage((m) => m.type === "pong" && m.client_ts_ms === 888001),
      hostWs.waitForMessage((m) => m.type === "pong" && m.client_ts_ms === 888002),
    ]);
    assert.equal(coalPong1.client_ts_ms, 888001);
    assert.equal(coalPong2.client_ts_ms, 888002);

    const fragText = JSON.stringify({ type: "ping", client_ts_ms: 999003 });
    const fragBuf = Buffer.from(fragText, "utf8");
    const frag1 = encodeMaskedFrame(0x1, fragBuf.subarray(0, 12), false);
    const frag2 = encodeMaskedFrame(0x0, fragBuf.subarray(12), true);
    hostWs.sendRaw(Buffer.concat([frag1, frag2]));
    const fragPong = await hostWs.waitForMessage(
      (m) => m.type === "pong" && m.client_ts_ms === 999003
    );
    assert.equal(fragPong.client_ts_ms, 999003);

    // Refresh JWT in-band via auth.refresh
    const rotRes = await fetch(`${baseHttpUrl}/api/v1/auth/refresh`, {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ refresh_token: host.refresh_token }),
    });
    assert.equal(rotRes.status, 200);
    const rotData = (await rotRes.json()) as AuthResp;
    hostWs.sendJson({ type: "auth.refresh", token: rotData.token });
    const authOk = await hostWs.waitForMessage((m) => m.type === "auth.ok");
    assert.equal(authOk.user_id, host.user.id);

    // Oversized > 65536 payload on auxiliary connection -> Close 1009
    const oversizeWs = await connectWs(guest.token, false);
    oversizeWs.sendRaw(encodeMaskedFrame(0x1, Buffer.alloc(65537, 0x61), true));
    const closeCode = await oversizeWs.waitForClose();
    assert.equal(closeCode, 1009);

    // 4. Two WS clients in an Arena room
    const createRoomRes = await fetch(`${baseHttpUrl}/api/v1/rooms`, {
      method: "POST",
      headers: {
        Authorization: `Bearer ${rotData.token}`,
        "Content-Type": "application/json",
      },
      body: JSON.stringify({
        name: "Moonlit Sakura WS Cup",
        chart_id: "sakura_bloom",
        chart_title: "Sakura Bloom",
        difficulty: "Hard",
        difficulty_level: 9.0,
        chart_hash: "hash_bloom_v320",
      }),
    });
    assert.equal(createRoomRes.status, 201);
    const createdRoom = (await createRoomRes.json()) as { code: string };
    const roomCode = createdRoom.code;

    // Host subscribes first
    hostWs.sendJson({ type: "arena.subscribe", code: roomCode.toLowerCase() });
    const hostInitState = await hostWs.waitForMessage(
      (m) => m.type === "arena.room_state" && m.code === roomCode
    );
    assert.equal((hostInitState.room as { players: unknown[] }).players.length, 1);

    // Guest joins via HTTP REST -> hostWs immediately receives arena.room_state push!
    const joinResPromise = fetch(`${baseHttpUrl}/api/v1/rooms/${roomCode}/join`, {
      method: "POST",
      headers: { Authorization: `Bearer ${guest.token}` },
    });
    const [joinRes, hostAfterGuestJoin] = await Promise.all([
      joinResPromise,
      hostWs.waitForMessage(
        (m) =>
          m.type === "arena.room_state" &&
          ((m.room as { players: unknown[] }).players?.length ?? 0) === 2
      ),
    ]);
    assert.equal(joinRes.status, 200);
    assert.equal((hostAfterGuestJoin.room as { players: unknown[] }).players.length, 2);

    // Guest subscribes over WS
    guestWs.sendJson({ type: "arena.subscribe", code: roomCode });
    const guestInitState = await guestWs.waitForMessage(
      (m) => m.type === "arena.room_state" && m.code === roomCode
    );
    assert.equal((guestInitState.room as { players: unknown[] }).players.length, 2);

    // Non-host chart select returns error frame without dropping WS connection
    guestWs.sendJson({
      type: "arena.select_chart",
      code: roomCode,
      chart_id: "illegal_pick",
      chart_title: "Illegal Pick",
      difficulty: "Expert",
      difficulty_level: 12.0,
    });
    const errEvt = await guestWs.waitForMessage((m) => m.type === "error");
    assert.equal(errEvt.req_type, "arena.select_chart");
    assert.match(String(errEvt.message), /host/i);

    // Host selects new chart over WS -> broadcasts arena.room_state to both clients
    hostWs.sendJson({
      type: "arena.select_chart",
      code: roomCode,
      chart_id: "night_sakura_storm",
      chart_title: "Night Sakura Storm",
      difficulty: "Master",
      difficulty_level: 13.5,
      chart_hash: "hash_storm_135",
    });
    const [hostChartEvt, guestChartEvt] = await Promise.all([
      hostWs.waitForMessage(
        (m) =>
          m.type === "arena.room_state" &&
          (m.room as { chart_id: string }).chart_id === "night_sakura_storm"
      ),
      guestWs.waitForMessage(
        (m) =>
          m.type === "arena.room_state" &&
          (m.room as { chart_id: string }).chart_id === "night_sakura_storm"
      ),
    ]);
    assert.equal((hostChartEvt.room as { difficulty: string }).difficulty, "Master");
    assert.equal((guestChartEvt.room as { difficulty_level: number }).difficulty_level, 13.5);

    // Guest toggles ready -> broadcasts arena.room_state
    guestWs.sendJson({ type: "arena.ready", code: roomCode, ready: true });
    await Promise.all([
      hostWs.waitForMessage(
        (m) =>
          m.type === "arena.room_state" &&
          (m.room as { players: Array<{ user_id: string; ready: boolean }> }).players.some(
            (p) => p.user_id === guest.user.id && p.ready
          )
      ),
      guestWs.waitForMessage(
        (m) =>
          m.type === "arena.room_state" &&
          (m.room as { players: Array<{ user_id: string; ready: boolean }> }).players.some(
            (p) => p.user_id === guest.user.id && p.ready
          )
      ),
    ]);

    // Host triggers start_match: true -> broadcasts arena.match_start (countdown_ms: 3000)
    hostWs.sendJson({ type: "arena.ready", code: roomCode, ready: true, start_match: true });
    const [hostStartEvt, guestStartEvt] = await Promise.all([
      hostWs.waitForMessage((m) => m.type === "arena.match_start"),
      guestWs.waitForMessage((m) => m.type === "arena.match_start"),
    ]);
    assert.equal(hostStartEvt.countdown_ms, 3000);
    assert.equal(guestStartEvt.countdown_ms, 3000);
    assert.equal((guestStartEvt.room as { status: string }).status, "playing");

    // Quick chat over WS -> broadcasts arena.chat_message
    guestWs.sendJson({ type: "arena.chat", code: roomCode, phrase_id: 1 });
    const [hostChatEvt, guestChatEvt] = await Promise.all([
      hostWs.waitForMessage((m) => m.type === "arena.chat_message"),
      guestWs.waitForMessage((m) => m.type === "arena.chat_message"),
    ]);
    assert.equal(typeof hostChatEvt.revision, "number");
    assert.equal(
      (guestChatEvt.room as { messages: Array<{ phrase_id: number }> }).messages.at(-1)?.phrase_id,
      1
    );

    // Rapid arena.live_score burst coalesced by 250ms trailing-edge throttle
    const burstStartMs = Date.now();
    for (const sc of [120000, 250000, 390000, 540000]) {
      hostWs.sendJson({
        type: "arena.live_score",
        code: roomCode,
        score: sc,
        accuracy: 99.1,
        combo: 120,
        max_combo: 120,
        grade: "A",
        finished: false,
      });
    }
    const throttledEvt = await guestWs.waitForMessage((m) => m.type === "arena.live_standings");
    const elapsedThrottleMs = Date.now() - burstStartMs;
    assert.equal(throttledEvt.finished_event, false);
    assert.ok(
      elapsedThrottleMs >= LIVE_SCORE_THROTTLE_MS - 60,
      `Expected ~250ms throttle, got ${elapsedThrottleMs}ms`
    );
    const hostInThrottled = (
      throttledEvt.room as { players: Array<{ user_id: string; score: number }> }
    ).players.find((p) => p.user_id === host.user.id);
    assert.equal(hostInThrottled?.score, 540000);
    // Drain matching throttled message on hostWs
    await hostWs.waitForMessage((m) => m.type === "arena.live_standings");
    assert.equal(
      guestWs.messages.filter((m) => m.type === "arena.live_standings").length,
      0,
      "Rapid live_score updates must coalesce into a single broadcast"
    );

    // Immediate finished: true bypasses pending 250ms throttle and clears timer
    hostWs.sendJson({
      type: "arena.live_score",
      code: roomCode,
      score: 820000,
      accuracy: 99.4,
      combo: 210,
      max_combo: 210,
      grade: "S",
      finished: false,
    });
    const finSendMs = Date.now();
    hostWs.sendJson({
      type: "arena.live_score",
      code: roomCode,
      score: 995400,
      accuracy: 99.85,
      combo: 300,
      max_combo: 300,
      grade: "S+",
      finished: true,
    });
    const immediateFinEvt = await guestWs.waitForMessage((m) => m.type === "arena.live_standings");
    const finLatencyMs = Date.now() - finSendMs;
    assert.equal(immediateFinEvt.finished_event, true);
    assert.ok(finLatencyMs < 180, `Expected immediate finished broadcast, took ${finLatencyMs}ms`);
    const hostFinalStanding = (
      immediateFinEvt.room as {
        players: Array<{ user_id: string; score: number; finished: boolean }>;
      }
    ).players.find((p) => p.user_id === host.user.id);
    assert.equal(hostFinalStanding?.score, 995400);
    assert.equal(hostFinalStanding?.finished, true);
    await hostWs.waitForMessage(
      (m) => m.type === "arena.live_standings" && m.finished_event === true
    );

    // Wait past 250ms to confirm pending throttle timer was cleared cleanly
    await new Promise((r) => setTimeout(r, LIVE_SCORE_THROTTLE_MS + 60));
    assert.equal(
      guestWs.messages.filter((m) => m.type === "arena.live_standings").length,
      0
    );

    // Hybrid HTTP REST mutation -> broadcasts live_standings & chat_message to WS subscriber!
    guestWs.sendJson({ type: "arena.unsubscribe", code: roomCode });
    guestWs.close();

    const httpProgRes = await fetch(`${baseHttpUrl}/api/v1/rooms/${roomCode}/progress`, {
      method: "POST",
      headers: {
        Authorization: `Bearer ${guest.token}`,
        "Content-Type": "application/json",
      },
      body: JSON.stringify({
        score: 988200,
        accuracy: 99.2,
        combo: 280,
        max_combo: 290,
        grade: "S",
        finished: true,
      }),
    });
    assert.equal(httpProgRes.status, 200);
    const hybridStandings = await hostWs.waitForMessage(
      (m) =>
        m.type === "arena.live_standings" &&
        (m.room as { status: string }).status === "finished"
    );
    assert.equal(hybridStandings.finished_event, true);
    const finalPlayers = (
      hybridStandings.room as {
        players: Array<{ user_id: string; placement: number; score: number }>;
      }
    ).players;
    assert.equal(finalPlayers[0].user_id, host.user.id);
    assert.equal(finalPlayers[0].placement, 1);
    assert.equal(finalPlayers[1].user_id, guest.user.id);
    assert.equal(finalPlayers[1].placement, 2);
  } finally {
    for (const c of openWsClients) {
      c.close();
    }
    wsHub.close();
    await new Promise<void>((resolve) => server.close(() => resolve()));
    storage.close();
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test("Sakura Online Server v3.3.0 Market Cover/Preview Extraction, ETag 304, Lazy Backfill & HTTP Range 206/416/If-Range", async () => {
  const testBaseDir = path.dirname(fileURLToPath(import.meta.url));
  const tmpDir = fs.mkdtempSync(path.join(testBaseDir, ".sakura-srv-v330-"));
  const legacyDir = fs.mkdtempSync(path.join(testBaseDir, ".sakura-srv-v330-legacy-"));
  const storage = new SqliteStorageAdapter(tmpDir);
  const app = createApp({
    storage,
    jwtSecret: "v330-market-streaming-range-secret",
    serverVersion: "v3.3.0",
  });

  const makeSyntheticPng = (extraLen = 128): Buffer => {
    const header = Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]);
    const payload = Buffer.alloc(extraLen);
    for (let i = 0; i < extraLen; i++) payload[i] = (i * 37 + 13) & 0xff;
    return Buffer.concat([header, payload]);
  };

  const makeSyntheticJpeg = (extraLen = 96): Buffer => {
    const header = Buffer.from([0xff, 0xd8, 0xff, 0xe0]);
    const payload = Buffer.alloc(extraLen, 0xa5);
    return Buffer.concat([header, payload]);
  };

  const makeSyntheticWebp = (extraLen = 64): Buffer => {
    const header = Buffer.alloc(12);
    header.write("RIFF", 0, "ascii");
    header.writeUInt32LE(4 + extraLen, 4);
    header.write("WEBP", 8, "ascii");
    return Buffer.concat([header, Buffer.alloc(extraLen, 0x5a)]);
  };

  const makeSyntheticOgg = (extraLen = 2048): Buffer => {
    const header = Buffer.from("OggS", "ascii");
    const payload = Buffer.alloc(extraLen);
    for (let i = 0; i < extraLen; i++) payload[i] = (i * 73 + 29) & 0xff;
    return Buffer.concat([header, payload]);
  };

  const makeSyntheticFlac = (extraLen = 512): Buffer =>
    Buffer.concat([Buffer.from("fLaC", "ascii"), Buffer.alloc(extraLen, 0x33)]);

  const makeSyntheticMp3 = (extraLen = 512): Buffer =>
    Buffer.concat([Buffer.from([0x49, 0x44, 0x33, 0x04, 0x00]), Buffer.alloc(extraLen, 0x77)]);

  const makeSyntheticWav = (extraLen = 1024): Buffer => {
    const header = Buffer.alloc(12);
    header.write("RIFF", 0, "ascii");
    header.writeUInt32LE(4 + extraLen, 4);
    header.write("WAVE", 8, "ascii");
    const payload = Buffer.alloc(extraLen);
    for (let i = 0; i < extraLen; i++) payload[i] = (i * 19 + 7) & 0xff;
    return Buffer.concat([header, payload]);
  };

  let legacyStorage: SqliteStorageAdapter | null = null;

  try {
    // 1. Direct unit checks on extractSakuraMediaAssets (subfolder info.json, WebP/FLAC/MP3/JPEG, spoofed magic & size cap)
    const webpBytes = makeSyntheticWebp(80);
    const flacBytes = makeSyntheticFlac(320);
    const nestedZip = createStoreZipArchive({
      "sakura_sub/info.json": JSON.stringify({
        id: "nested_webp_flac",
        title: "Nested WebP FLAC",
        bpm: 160,
        cover_image: "jacket.webp",
        preview_file: "snippet.flac",
        preview_start_ms: 42500,
        difficulties: [{ name: "Hard", level: 8.0, chart_file: "hard.json" }],
      }),
      "sakura_sub/hard.json": JSON.stringify({
        keyboard_notes: [{ lane: 0, time: 500, duration: 0 }],
        mouse_notes: [],
      }),
      "sakura_sub/jacket.webp": webpBytes,
      "sakura_sub/snippet.flac": flacBytes,
    });
    const extractedNested = extractSakuraMediaAssets(nestedZip);
    assert.ok(extractedNested.cover);
    assert.equal(extractedNested.cover.mimeType, "image/webp");
    assert.equal(extractedNested.cover.extension, ".webp");
    assert.match(extractedNested.cover.etag, /^"[0-9a-f]{32}"$/);
    assert.deepEqual(extractedNested.cover.buffer, webpBytes);
    assert.ok(extractedNested.preview);
    assert.equal(extractedNested.preview.mimeType, "audio/flac");
    assert.equal(extractedNested.preview.extension, ".flac");
    assert.equal(extractedNested.previewStartMs, 42500);

    const mp3FallbackZip = createStoreZipArchive({
      "info.json": JSON.stringify({
        id: "fallback_mp3",
        title: "Fallback MP3",
        bpm: 140,
        cover: "../unsafe_escape.png",
        preview_time_ms: 15000,
        difficulties: [{ name: "Normal", level: 5.0, chart_file: "normal.json" }],
      }),
      "normal.json": JSON.stringify({ keyboard_notes: [{ lane: 1, time: 300, duration: 0 }], mouse_notes: [] }),
      "bg.jpg": makeSyntheticJpeg(60),
      "music.mp3": makeSyntheticMp3(240),
    });
    const extractedFb = extractSakuraMediaAssets(mp3FallbackZip);
    assert.equal(extractedFb.cover?.mimeType, "image/jpeg");
    assert.equal(extractedFb.cover?.extension, ".jpg");
    assert.equal(extractedFb.preview?.mimeType, "audio/mpeg");
    assert.equal(extractedFb.preview?.extension, ".mp3");
    assert.equal(extractedFb.previewStartMs, 15000);

    const spoofedAndOversizeZip = createStoreZipArchive({
      "info.json": JSON.stringify({
        id: "spoofed_media",
        title: "Spoofed Media",
        bpm: 130,
        difficulties: [{ name: "Normal", level: 4.0, chart_file: "normal.json" }],
      }),
      "normal.json": JSON.stringify({ keyboard_notes: [{ lane: 0, time: 200, duration: 0 }], mouse_notes: [] }),
      "cover.png": makeSyntheticPng(8 * 1024 * 1024 + 32),
      "cover.jpg": Buffer.from("<script>not-a-jpeg</script>", "utf8"),
      "preview.ogg": Buffer.from("NOT_OGG_PAYLOAD", "utf8"),
    });
    const extractedSpoof = extractSakuraMediaAssets(spoofedAndOversizeZip);
    assert.equal(extractedSpoof.cover, null);
    assert.equal(extractedSpoof.preview, null);

    // 2. Register user & upload chart with PNG cover + OGG preview, plus a bare chart without media
    const regRes = await app.request("/api/v1/auth/register", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ username: "CharterV330", password: "sakura_v330_secret" }),
    });
    assert.equal(regRes.status, 201);
    const { token } = (await regRes.json()) as { token: string };

    const coverPng = makeSyntheticPng(512);
    const previewOgg = makeSyntheticOgg(2400);
    const expectedCoverEtag = `"${crypto.createHash("sha256").update(coverPng).digest("hex").slice(0, 32)}"`;
    const expectedPreviewEtag = `"${crypto.createHash("sha256").update(previewOgg).digest("hex").slice(0, 32)}"`;

    const richZip = createStoreZipArchive({
      "info.json": JSON.stringify({
        id: "sakura_stream_v330",
        title: "Sakura Stream v3.3",
        artist: "Sakura Synth",
        charter: "CharterV330",
        bpm: 182,
        cover: "cover.png",
        music: "audio.ogg",
        preview_start_ms: 18500,
        difficulties: [{ name: "Expert", level: 12.4, chart_file: "expert.json" }],
      }),
      "expert.json": JSON.stringify({
        version: 3,
        keyboard_notes: [
          { lane: 0, time: 400, duration: 0 },
          { lane: 2, time: 650, duration: 150 },
          { lane: 3, time: 950, duration: 0 },
        ],
        mouse_notes: [{ time: 800, x: 0.4, y: 0.6, slider_duration: 0 }],
      }),
      "cover.png": coverPng,
      "audio.ogg": previewOgg,
    });
    const richZipSha = crypto.createHash("sha256").update(richZip).digest("hex");

    const upRich = await app.request("/api/v1/charts", {
      method: "POST",
      headers: { Authorization: `Bearer ${token}`, "Content-Type": "application/octet-stream" },
      body: new Uint8Array(richZip),
    });
    assert.equal(upRich.status, 201);
    const upRichJson = (await upRich.json()) as {
      chart: {
        id: string;
        has_cover: boolean;
        cover_url: string;
        has_preview: boolean;
        preview_url: string;
        preview_start_ms: number;
      };
    };
    assert.equal(upRichJson.chart.id, "sakura_stream_v330");
    assert.equal(upRichJson.chart.has_cover, true);
    assert.equal(upRichJson.chart.cover_url, "/api/v1/market/charts/sakura_stream_v330/cover");
    assert.equal(upRichJson.chart.has_preview, true);
    assert.equal(upRichJson.chart.preview_url, "/api/v1/market/charts/sakura_stream_v330/preview");
    assert.equal(upRichJson.chart.preview_start_ms, 18500);
    assert.equal(
      fs.existsSync(path.join(tmpDir, "market_media", "sakura_stream_v330", "cover.png")),
      true
    );
    assert.equal(
      fs.existsSync(path.join(tmpDir, "market_media", "sakura_stream_v330", "preview.ogg")),
      true
    );

    const bareZip = createStoreZipArchive({
      "info.json": JSON.stringify({
        id: "bare_chart_v330",
        title: "Bare Chart",
        bpm: 120,
        difficulties: [{ name: "Normal", level: 3.5, chart_file: "normal.json" }],
      }),
      "normal.json": JSON.stringify({
        keyboard_notes: [{ lane: 1, time: 500, duration: 0 }],
        mouse_notes: [],
      }),
    });
    const upBare = await app.request("/api/v1/charts", {
      method: "POST",
      headers: { Authorization: `Bearer ${token}`, "Content-Type": "application/octet-stream" },
      body: new Uint8Array(bareZip),
    });
    assert.equal(upBare.status, 201);
    const upBareJson = (await upBare.json()) as {
      chart: { has_cover: boolean; cover_url: string; has_preview: boolean; preview_url: string; preview_start_ms: number };
    };
    assert.equal(upBareJson.chart.has_cover, false);
    assert.equal(upBareJson.chart.cover_url, "");
    assert.equal(upBareJson.chart.has_preview, false);
    assert.equal(upBareJson.chart.preview_url, "");
    assert.equal(upBareJson.chart.preview_start_ms, 0);

    assert.equal((await app.request("/api/v1/market/charts/bare_chart_v330/cover")).status, 404);
    assert.equal((await app.request("/api/v1/market/charts/bare_chart_v330/preview")).status, 404);
    assert.equal((await app.request("/api/v1/market/charts/no_such_chart/cover")).status, 404);
    assert.equal((await app.request("/api/v1/market/charts/no_such_chart/preview")).status, 404);
    assert.equal((await app.request("/api/v1/market/charts/no_such_chart/download")).status, 404);

    // 3. Cover endpoint 200 binary + ETag 304 Not Modified
    const cov200 = await app.request("/api/v1/market/charts/sakura_stream_v330/cover");
    assert.equal(cov200.status, 200);
    assert.equal(cov200.headers.get("Content-Type"), "image/png");
    assert.equal(cov200.headers.get("Content-Length"), String(coverPng.length));
    assert.equal(cov200.headers.get("ETag"), expectedCoverEtag);
    assert.equal(
      cov200.headers.get("Cache-Control"),
      "public, max-age=86400, stale-while-revalidate=604800"
    );
    assert.deepEqual(Buffer.from(await cov200.arrayBuffer()), coverPng);

    const cov304 = await app.request("/api/v1/market/charts/sakura_stream_v330/cover", {
      headers: { "If-None-Match": expectedCoverEtag },
    });
    assert.equal(cov304.status, 304);
    assert.equal(cov304.headers.get("ETag"), expectedCoverEtag);
    assert.equal(
      cov304.headers.get("Cache-Control"),
      "public, max-age=86400, stale-while-revalidate=604800"
    );
    assert.equal((await cov304.arrayBuffer()).byteLength, 0);

    // 4. Preview endpoint 200, ETag 304, Range 206 & 416
    const prev200 = await app.request("/api/v1/market/charts/sakura_stream_v330/preview");
    assert.equal(prev200.status, 200);
    assert.equal(prev200.headers.get("Content-Type"), "audio/ogg");
    assert.equal(prev200.headers.get("Accept-Ranges"), "bytes");
    assert.equal(prev200.headers.get("ETag"), expectedPreviewEtag);
    assert.equal(prev200.headers.get("Content-Length"), String(previewOgg.length));
    assert.deepEqual(Buffer.from(await prev200.arrayBuffer()), previewOgg);

    const prev304 = await app.request("/api/v1/market/charts/sakura_stream_v330/preview", {
      headers: { "If-None-Match": `W/${expectedPreviewEtag}` },
    });
    assert.equal(prev304.status, 304);
    assert.equal((await prev304.arrayBuffer()).byteLength, 0);

    const prev206 = await app.request("/api/v1/market/charts/sakura_stream_v330/preview", {
      headers: { Range: "bytes=0-255" },
    });
    assert.equal(prev206.status, 206);
    assert.equal(prev206.headers.get("Content-Range"), `bytes 0-255/${previewOgg.length}`);
    assert.equal(prev206.headers.get("Content-Length"), "256");
    assert.deepEqual(Buffer.from(await prev206.arrayBuffer()), previewOgg.subarray(0, 256));

    const prev416 = await app.request("/api/v1/market/charts/sakura_stream_v330/preview", {
      headers: { Range: `bytes=${previewOgg.length + 100}-` },
    });
    assert.equal(prev416.status, 416);
    assert.equal(prev416.headers.get("Content-Range"), `bytes */${previewOgg.length}`);

    // 5. Download endpoints (/api/v1/market/charts/:id/download & /api/v1/charts/:id/download): HEAD, 416, 206 chunks, suffix, If-Range
    const getDownloadsCount = async (): Promise<number> => {
      const dRes = await app.request("/api/v1/charts/sakura_stream_v330");
      const dJson = (await dRes.json()) as { chart: { downloads: number } };
      return dJson.chart.downloads;
    };

    for (const dlPath of [
      "/api/v1/market/charts/sakura_stream_v330/download",
      "/api/v1/charts/sakura_stream_v330/download",
    ]) {
      const headRes = await app.request(dlPath, { method: "HEAD" });
      assert.equal(headRes.status, 200);
      assert.equal(headRes.headers.get("Accept-Ranges"), "bytes");
      assert.equal(headRes.headers.get("ETag"), `"${richZipSha}"`);
      assert.equal(headRes.headers.get("X-Sakura-Sha256"), richZipSha);
      assert.equal(headRes.headers.get("Content-Type"), "application/octet-stream");
      assert.equal(
        headRes.headers.get("Content-Disposition"),
        'attachment; filename="sakura_stream_v330.sakura"'
      );
      assert.equal(headRes.headers.get("Content-Length"), String(richZip.length));
      assert.equal((await headRes.arrayBuffer()).byteLength, 0);
    }
    assert.equal(await getDownloadsCount(), 0, "HEAD must not increment downloads");

    for (const badRange of [
      `bytes=${richZip.length}-`,
      "bytes=500-200",
      "bytes=0-10, 20-30",
      "items=0-64",
      "bytes=-0",
    ]) {
      const r416 = await app.request("/api/v1/market/charts/sakura_stream_v330/download", {
        headers: { Range: badRange },
      });
      assert.equal(r416.status, 416, `Expected 416 for Range: ${badRange}`);
      assert.equal(r416.headers.get("Content-Range"), `bytes */${richZip.length}`);
    }
    assert.equal(await getDownloadsCount(), 0, "416 must not increment downloads");

    const cut1 = 350;
    const cut2 = 900;
    const part1 = await app.request("/api/v1/market/charts/sakura_stream_v330/download", {
      headers: { Range: `bytes=0-${cut1 - 1}` },
    });
    assert.equal(part1.status, 206);
    assert.equal(part1.headers.get("Content-Range"), `bytes 0-${cut1 - 1}/${richZip.length}`);
    assert.equal(part1.headers.get("Content-Length"), String(cut1));
    assert.equal(await getDownloadsCount(), 1, "Range starting at 0 increments downloads once");

    const part2 = await app.request("/api/v1/market/charts/sakura_stream_v330/download", {
      headers: { Range: `bytes=${cut1}-${cut2 - 1}`, "If-Range": `"${richZipSha}"` },
    });
    assert.equal(part2.status, 206);
    assert.equal(part2.headers.get("Content-Range"), `bytes ${cut1}-${cut2 - 1}/${richZip.length}`);
    assert.equal(await getDownloadsCount(), 1, "Continuation Range (start > 0) must not increment downloads");

    const part3 = await app.request("/api/v1/charts/sakura_stream_v330/download", {
      headers: { Range: `bytes=${cut2}-`, "If-Range": richZipSha },
    });
    assert.equal(part3.status, 206);
    assert.equal(
      part3.headers.get("Content-Range"),
      `bytes ${cut2}-${richZip.length - 1}/${richZip.length}`
    );
    assert.equal(await getDownloadsCount(), 1);

    const reassembled = Buffer.concat([
      Buffer.from(await part1.arrayBuffer()),
      Buffer.from(await part2.arrayBuffer()),
      Buffer.from(await part3.arrayBuffer()),
    ]);
    assert.equal(crypto.createHash("sha256").update(reassembled).digest("hex"), richZipSha);

    const suffixRes = await app.request("/api/v1/charts/sakura_stream_v330/download", {
      headers: { Range: "bytes=-128" },
    });
    assert.equal(suffixRes.status, 206);
    assert.equal(
      suffixRes.headers.get("Content-Range"),
      `bytes ${richZip.length - 128}-${richZip.length - 1}/${richZip.length}`
    );
    assert.deepEqual(Buffer.from(await suffixRes.arrayBuffer()), richZip.subarray(richZip.length - 128));
    assert.equal(await getDownloadsCount(), 1);

    const staleIfRangeRes = await app.request("/api/v1/market/charts/sakura_stream_v330/download", {
      headers: { Range: "bytes=200-499", "If-Range": '"stale_outdated_sha256"' },
    });
    assert.equal(staleIfRangeRes.status, 200);
    assert.equal(staleIfRangeRes.headers.get("Content-Length"), String(richZip.length));
    assert.deepEqual(Buffer.from(await staleIfRangeRes.arrayBuffer()), richZip);
    assert.equal(await getDownloadsCount(), 2);

    const fullDlRes = await app.request("/api/v1/market/charts/sakura_stream_v330/download");
    assert.equal(fullDlRes.status, 200);
    assert.equal(fullDlRes.headers.get("ETag"), `"${richZipSha}"`);
    assert.equal(await getDownloadsCount(), 3);

    // 6. SQLite pre-v3.3.0 schema migration idempotency & lazy backfill of legacy .sakura packages
    fs.mkdirSync(path.join(legacyDir, "charts"), { recursive: true });
    const preV33Db = new DatabaseSync(path.join(legacyDir, "online.db"));
    preV33Db.exec(`
      CREATE TABLE users (
        id TEXT PRIMARY KEY,
        username TEXT NOT NULL UNIQUE COLLATE NOCASE,
        password_hash TEXT NOT NULL,
        is_guest INTEGER NOT NULL DEFAULT 0,
        dan_badge TEXT NOT NULL DEFAULT '',
        created_at INTEGER NOT NULL
      );
      CREATE TABLE market_charts (
        id TEXT PRIMARY KEY,
        chart_slug TEXT NOT NULL,
        uploader_id TEXT NOT NULL,
        uploader_name TEXT NOT NULL,
        title TEXT NOT NULL,
        artist TEXT NOT NULL,
        charter TEXT NOT NULL,
        description TEXT NOT NULL DEFAULT '',
        bpm REAL NOT NULL,
        min_level REAL NOT NULL,
        max_level REAL NOT NULL,
        tags_json TEXT NOT NULL DEFAULT '[]',
        difficulties_json TEXT NOT NULL DEFAULT '[]',
        package_sha256 TEXT NOT NULL,
        content_hash TEXT NOT NULL,
        package_size INTEGER NOT NULL,
        downloads INTEGER NOT NULL DEFAULT 0,
        rating_sum INTEGER NOT NULL DEFAULT 0,
        rating_count INTEGER NOT NULL DEFAULT 0,
        rating_avg REAL NOT NULL DEFAULT 0,
        created_at INTEGER NOT NULL,
        updated_at INTEGER NOT NULL,
        FOREIGN KEY(uploader_id) REFERENCES users(id)
      );
    `);
    const legacyJpeg = makeSyntheticJpeg(200);
    const legacyWav = makeSyntheticWav(900);
    const legacyZip = createStoreZipArchive({
      "info.json": JSON.stringify({
        id: "legacy_bloom_v320",
        title: "Legacy Bloom",
        artist: "Old Composer",
        charter: "LegacyAuthor",
        bpm: 150,
        background: "bg.jpg",
        audio: "track.wav",
        preview_start_ms: 9200,
        difficulties: [{ name: "Hard", level: 7.5, chart_file: "hard.json" }],
      }),
      "hard.json": JSON.stringify({ keyboard_notes: [{ lane: 2, time: 600, duration: 0 }], mouse_notes: [] }),
      "bg.jpg": legacyJpeg,
      "track.wav": legacyWav,
    });
    fs.writeFileSync(path.join(legacyDir, "charts", "legacy_bloom_v320.sakura"), legacyZip);
    const legacySha = crypto.createHash("sha256").update(legacyZip).digest("hex");
    preV33Db.prepare("INSERT INTO users (id, username, password_hash, is_guest, dan_badge, created_at) VALUES ('u_leg', 'LegacyAuthor', '', 0, '', 1700000000)").run();
    preV33Db.prepare(`
      INSERT INTO market_charts (
        id, chart_slug, uploader_id, uploader_name, title, artist, charter, description,
        bpm, min_level, max_level, tags_json, difficulties_json, package_sha256,
        content_hash, package_size, downloads, rating_sum, rating_count, rating_avg, created_at, updated_at
      ) VALUES (
        'legacy_bloom_v320', 'legacy_bloom_v320', 'u_leg', 'LegacyAuthor', 'Legacy Bloom', 'Old Composer', 'LegacyAuthor', '',
        150, 7.5, 7.5, '[]', '[{"name":"Hard","level":7.5,"chartFile":"hard.json","noteCount":1}]',
        ?, 'hash_leg', ?, 0, 0, 0, 0, 1700000000, 1700000000
      )
    `).run(legacySha, legacyZip.length);
    preV33Db.close();

    const firstMig = new SqliteStorageAdapter(legacyDir);
    firstMig.close();
    legacyStorage = new SqliteStorageAdapter(legacyDir);
    const legacyApp = createApp({ storage: legacyStorage, jwtSecret: "legacy-secret", serverVersion: "v3.3.0" });

    assert.equal(
      fs.existsSync(path.join(legacyDir, "market_media", "legacy_bloom_v320", "cover.jpg")),
      false
    );

    const legCovRes = await legacyApp.request("/api/v1/market/charts/legacy_bloom_v320/cover");
    assert.equal(legCovRes.status, 200);
    assert.equal(legCovRes.headers.get("Content-Type"), "image/jpeg");
    assert.deepEqual(Buffer.from(await legCovRes.arrayBuffer()), legacyJpeg);
    assert.equal(
      fs.existsSync(path.join(legacyDir, "market_media", "legacy_bloom_v320", "cover.jpg")),
      true
    );
    assert.equal(
      fs.existsSync(path.join(legacyDir, "market_media", "legacy_bloom_v320", "preview.wav")),
      true
    );

    const legPrevRes = await legacyApp.request("/api/v1/market/charts/legacy_bloom_v320/preview");
    assert.equal(legPrevRes.status, 200);
    assert.equal(legPrevRes.headers.get("Content-Type"), "audio/wav");
    assert.deepEqual(Buffer.from(await legPrevRes.arrayBuffer()), legacyWav);

    const legMetaRes = await legacyApp.request("/api/v1/charts/legacy_bloom_v320");
    assert.equal(legMetaRes.status, 200);
    const legMetaJson = (await legMetaRes.json()) as {
      chart: { has_cover: boolean; cover_url: string; has_preview: boolean; preview_url: string; preview_start_ms: number };
    };
    assert.equal(legMetaJson.chart.has_cover, true);
    assert.equal(legMetaJson.chart.cover_url, "/api/v1/market/charts/legacy_bloom_v320/cover");
    assert.equal(legMetaJson.chart.has_preview, true);
    assert.equal(legMetaJson.chart.preview_url, "/api/v1/market/charts/legacy_bloom_v320/preview");
    assert.equal(legMetaJson.chart.preview_start_ms, 9200);
  } finally {
    legacyStorage?.close();
    storage.close();
    fs.rmSync(tmpDir, { recursive: true, force: true });
    fs.rmSync(legacyDir, { recursive: true, force: true });
  }
});

import { spawnSync } from "node:child_process";
import crypto from "node:crypto";
import zlib from "node:zlib";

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

export interface DifficultySummary {
  name: string;
  level: number;
  chartFile: string;
  noteCount: number;
}

export interface ValidatedSakuraPackage {
  chartSlug: string;
  title: string;
  artist: string;
  charter: string;
  description: string;
  bpm: number;
  minLevel: number;
  maxLevel: number;
  tags: string[];
  difficulties: DifficultySummary[];
  packageSha256: string;
  contentHash: string;
  packageSize: number;
}

const CRC_TABLE = (() => {
  const table = new Uint32Array(256);
  for (let i = 0; i < 256; i++) {
    let c = i;
    for (let k = 0; k < 8; k++) {
      c = (c & 1) !== 0 ? (0xedb88320 ^ (c >>> 1)) >>> 0 : c >>> 1;
    }
    table[i] = c >>> 0;
  }
  return table;
})();

export function computeCrc32(buf: Buffer): number {
  let crc = 0xffffffff;
  for (let i = 0; i < buf.length; i++) {
    crc = (CRC_TABLE[(crc ^ buf[i]) & 0xff] ^ (crc >>> 8)) >>> 0;
  }
  return (crc ^ 0xffffffff) >>> 0;
}

function isSafeArchivePath(rawName: string): boolean {
  if (!rawName || rawName.length > 512) return false;
  if (rawName.includes("\0") || rawName.includes(":") || rawName.startsWith("/") || rawName.startsWith("\\")) {
    return false;
  }
  const normalized = rawName.replace(/\\/g, "/");
  for (const part of normalized.split("/")) {
    if (part === ".." || part === ".") return false;
  }
  return true;
}

export function extractZipEntries(zipBuf: Buffer, maxTotalBytes = 64 * 1024 * 1024): Map<string, Buffer> {
  if (zipBuf.length < 22) {
    throw new Error("Invalid .sakura archive: file too small.");
  }
  let eocdOffset = -1;
  const minSearch = Math.max(0, zipBuf.length - 65557);
  for (let i = zipBuf.length - 22; i >= minSearch; i--) {
    if (zipBuf.readUInt32LE(i) === 0x06054b50) {
      eocdOffset = i;
      break;
    }
  }
  if (eocdOffset < 0) {
    throw new Error("Invalid .sakura archive: missing PKZIP End-of-Central-Directory.");
  }

  const entryCount = zipBuf.readUInt16LE(eocdOffset + 10);
  const cdSize = zipBuf.readUInt32LE(eocdOffset + 12);
  const cdOffset = zipBuf.readUInt32LE(eocdOffset + 16);
  if (entryCount === 0 || entryCount > 512) {
    throw new Error("Invalid .sakura archive: entry count out of allowed range (1..512).");
  }
  if (cdOffset + cdSize > eocdOffset) {
    throw new Error("Invalid .sakura archive: corrupted central directory bounds.");
  }

  const files = new Map<string, Buffer>();
  let ptr = cdOffset;
  let totalUncompressed = 0;

  for (let idx = 0; idx < entryCount; idx++) {
    if (ptr + 46 > eocdOffset || zipBuf.readUInt32LE(ptr) !== 0x02014b50) {
      throw new Error("Invalid .sakura archive: bad central directory header.");
    }
    const method = zipBuf.readUInt16LE(ptr + 10);
    const expectedCrc = zipBuf.readUInt32LE(ptr + 16);
    const compSize = zipBuf.readUInt32LE(ptr + 20);
    const uncompSize = zipBuf.readUInt32LE(ptr + 24);
    const nameLen = zipBuf.readUInt16LE(ptr + 28);
    const extraLen = zipBuf.readUInt16LE(ptr + 30);
    const commentLen = zipBuf.readUInt16LE(ptr + 32);
    const externalAttr = zipBuf.readUInt32LE(ptr + 38);
    const localHeaderOffset = zipBuf.readUInt32LE(ptr + 42);

    const unixMode = (externalAttr >>> 16) & 0xf000;
    if (unixMode === 0xa000) {
      throw new Error("Archive symlinks are forbidden.");
    }

    const rawName = zipBuf.subarray(ptr + 46, ptr + 46 + nameLen).toString("utf8");
    ptr += 46 + nameLen + extraLen + commentLen;

    const normName = rawName.replace(/\\/g, "/");
    if (normName.endsWith("/")) continue;
    if (!isSafeArchivePath(normName)) {
      throw new Error(`Unsafe path in .sakura archive: ${rawName}`);
    }

    totalUncompressed += uncompSize;
    if (totalUncompressed > maxTotalBytes) {
      throw new Error("Uncompressed .sakura package exceeds maximum allowed size.");
    }

    if (localHeaderOffset + 30 > cdOffset || zipBuf.readUInt32LE(localHeaderOffset) !== 0x04034b50) {
      throw new Error("Corrupted local file header in .sakura archive.");
    }
    const localNameLen = zipBuf.readUInt16LE(localHeaderOffset + 26);
    const localExtraLen = zipBuf.readUInt16LE(localHeaderOffset + 28);
    const dataStart = localHeaderOffset + 30 + localNameLen + localExtraLen;
    const dataEnd = dataStart + compSize;
    if (dataEnd > cdOffset) {
      throw new Error("Truncated entry payload in .sakura archive.");
    }

    const rawSlice = zipBuf.subarray(dataStart, dataEnd);
    let content: Buffer;
    if (method === 0) {
      content = Buffer.from(rawSlice);
    } else if (method === 8) {
      content = zlib.inflateRawSync(rawSlice, { maxOutputLength: maxTotalBytes });
    } else {
      throw new Error(`Unsupported ZIP compression method: ${method}`);
    }

    if (content.length !== uncompSize) {
      throw new Error(`Size mismatch for ${normName}`);
    }
    if (computeCrc32(content) !== expectedCrc) {
      throw new Error(`CRC32 mismatch for ${normName}`);
    }
    files.set(normName, content);
  }

  return files;
}

export function createStoreZipArchive(entries: Record<string, Buffer | string>): Buffer {
  const names = Object.keys(entries).sort();
  const localParts: Buffer[] = [];
  const centralParts: Buffer[] = [];
  let offset = 0;

  for (const rawName of names) {
    const nameBuf = Buffer.from(rawName, "utf8");
    const dataBuf = Buffer.isBuffer(entries[rawName]) ? (entries[rawName] as Buffer) : Buffer.from(entries[rawName] as string, "utf8");
    const crc = computeCrc32(dataBuf);

    const lh = Buffer.alloc(30);
    lh.writeUInt32LE(0x04034b50, 0);
    lh.writeUInt16LE(20, 4);
    lh.writeUInt16LE(0x0800, 6);
    lh.writeUInt16LE(0, 8);
    lh.writeUInt32LE(crc, 14);
    lh.writeUInt32LE(dataBuf.length, 18);
    lh.writeUInt32LE(dataBuf.length, 22);
    lh.writeUInt16LE(nameBuf.length, 26);
    localParts.push(lh, nameBuf, dataBuf);

    const ch = Buffer.alloc(46);
    ch.writeUInt32LE(0x02014b50, 0);
    ch.writeUInt16LE(20, 4);
    ch.writeUInt16LE(20, 6);
    ch.writeUInt16LE(0x0800, 8);
    ch.writeUInt16LE(0, 10);
    ch.writeUInt32LE(crc, 16);
    ch.writeUInt32LE(dataBuf.length, 20);
    ch.writeUInt32LE(dataBuf.length, 24);
    ch.writeUInt16LE(nameBuf.length, 28);
    ch.writeUInt32LE(offset, 42);
    centralParts.push(ch, nameBuf);

    offset += 30 + nameBuf.length + dataBuf.length;
  }

  const cdBuf = Buffer.concat(centralParts);
  const eocd = Buffer.alloc(22);
  eocd.writeUInt32LE(0x06054b50, 0);
  eocd.writeUInt16LE(names.length, 8);
  eocd.writeUInt16LE(names.length, 10);
  eocd.writeUInt32LE(cdBuf.length, 12);
  eocd.writeUInt32LE(offset, 16);
  return Buffer.concat([...localParts, cdBuf, eocd]);
}

export function validateSakuraPackage(zipBuf: Buffer, customDescription = ""): ValidatedSakuraPackage {
  if (zipBuf.length > 64 * 1024 * 1024) {
    throw new Error("Package exceeds 64 MB upload limit.");
  }
  const entries = extractZipEntries(zipBuf);
  let prefix = "";
  if (!entries.has("info.json")) {
    for (const key of entries.keys()) {
      if (key.endsWith("/info.json") && key.split("/").length === 2) {
        prefix = key.slice(0, key.length - "info.json".length);
        break;
      }
    }
  }
  const infoRaw = entries.get(`${prefix}info.json`);
  if (!infoRaw) {
    throw new Error("Missing info.json in .sakura package.");
  }

  let info: Record<string, unknown>;
  try {
    info = JSON.parse(infoRaw.toString("utf8")) as Record<string, unknown>;
  } catch {
    throw new Error("Invalid JSON in info.json.");
  }

  const rawId = typeof info.id === "string" ? info.id.trim() : "";
  const title = typeof info.title === "string" ? info.title.trim() : "";
  const artist = typeof info.artist === "string" ? info.artist.trim() : "Unknown";
  const charter = typeof info.charter === "string" ? info.charter.trim() : "Unknown";
  const description = (customDescription || (typeof info.description === "string" ? info.description : typeof info.source === "string" ? info.source : "")).trim().slice(0, 500);
  const bpm = Number(info.bpm ?? 120);

  if (info.version !== undefined && info.version !== null) {
    const infoVersion = Number(info.version);
    if (!Number.isInteger(infoVersion) || infoVersion < 1 || infoVersion > 4) {
      throw new Error("info.json version must be in 1..4.");
    }
  }
  if (!title) throw new Error("info.json requires a non-empty title.");
  if (!Number.isFinite(bpm) || bpm <= 0 || bpm > 1000) {
    throw new Error("info.json bpm must be in (0, 1000].");
  }

  const rawSlug = (rawId || title).toLowerCase().replace(/[^a-z0-9_\u4e00-\u9fa5-]+/g, "_").replace(/^_+|_+$/g, "").slice(0, 48) || "chart";
  const tags: string[] = [];
  if (Array.isArray(info.tags)) {
    for (const t of info.tags) {
      if (typeof t === "string" && t.trim().length > 0 && tags.length < 12) {
        tags.push(t.trim().slice(0, 24));
      }
    }
  }

  const rawDiffs = info.difficulties;
  if (!Array.isArray(rawDiffs) || rawDiffs.length === 0 || rawDiffs.length > 16) {
    throw new Error("info.json must define 1..16 difficulties.");
  }

  const contentHasher = crypto.createHash("sha256");
  contentHasher.update(infoRaw);

  const difficulties: DifficultySummary[] = [];
  let minLevel = Infinity;
  let maxLevel = -Infinity;
  let totalNotesAcrossPackage = 0;

  for (const d of rawDiffs) {
    if (!d || typeof d !== "object") throw new Error("Malformed difficulty entry in info.json.");
    const dobj = d as Record<string, unknown>;
    const diffName = typeof dobj.name === "string" ? dobj.name.trim() : "Normal";
    const level = Number(dobj.level ?? 1);
    const chartFile = typeof dobj.chart_file === "string" ? dobj.chart_file : typeof dobj.chartFile === "string" ? dobj.chartFile : "";
    if (!diffName || !chartFile || !isSafeArchivePath(chartFile)) {
      throw new Error(`Invalid chart_file in difficulty '${diffName}'.`);
    }
    if (!Number.isFinite(level) || level < 0 || level > 100) {
      throw new Error(`Difficulty level out of range [0, 100] in '${diffName}'.`);
    }
    const chartRaw = entries.get(`${prefix}${chartFile.replace(/\\/g, "/")}`);
    if (!chartRaw) {
      throw new Error(`Difficulty file '${chartFile}' missing from .sakura archive.`);
    }
    contentHasher.update(chartRaw);

    let chartJson: Record<string, unknown>;
    try {
      chartJson = JSON.parse(chartRaw.toString("utf8")) as Record<string, unknown>;
    } catch {
      throw new Error(`Invalid JSON in difficulty '${chartFile}'.`);
    }

    if (chartJson.version !== undefined && chartJson.version !== null) {
      const chartVersion = Number(chartJson.version);
      if (!Number.isInteger(chartVersion) || chartVersion < 1 || chartVersion > 4) {
        throw new Error(`Unsupported chart version in '${chartFile}'.`);
      }
    }

    if (chartJson.stage_events !== undefined && chartJson.stage_events !== null) {
      if (!Array.isArray(chartJson.stage_events) || chartJson.stage_events.length > 10000) {
        throw new Error(`Invalid stage_events in '${chartFile}'.`);
      }
      for (const rawEv of chartJson.stage_events) {
        if (!rawEv || typeof rawEv !== "object" || Array.isArray(rawEv)) {
          throw new Error(`Invalid stage_event in '${chartFile}'.`);
        }
        const ev = rawEv as Record<string, unknown>;
        const time = Number(ev.time ?? 0);
        const dur = Number(ev.duration ?? 600);
        const type = ev.type === undefined || ev.type === null ? "pulse" : typeof ev.type === "string" ? ev.type : "";
        const intensity = Number(ev.intensity ?? 0.5);
        if (
          !Number.isFinite(time) || time < 0 || time > 3600000 ||
          !Number.isFinite(dur) || dur < 0 || dur > 3600000 ||
          !Number.isFinite(intensity) || intensity < 0 || intensity > 4 ||
          !type
        ) {
          throw new Error(`Invalid stage_event in '${chartFile}'.`);
        }
        if (ev.color !== undefined && ev.color !== null) {
          if (
            !Array.isArray(ev.color) || ev.color.length < 3 ||
            !Number.isFinite(Number(ev.color[0])) ||
            !Number.isFinite(Number(ev.color[1])) ||
            !Number.isFinite(Number(ev.color[2]))
          ) {
            throw new Error(`Invalid stage_event color in '${chartFile}'.`);
          }
        }
      }
    }

    if (chartJson.lyrics !== undefined && chartJson.lyrics !== null) {
      if (!Array.isArray(chartJson.lyrics) || chartJson.lyrics.length > 5000) {
        throw new Error(`Invalid lyrics in '${chartFile}'.`);
      }
      for (const rawLy of chartJson.lyrics) {
        if (!rawLy || typeof rawLy !== "object" || Array.isArray(rawLy)) {
          throw new Error(`Invalid lyric entry in '${chartFile}'.`);
        }
        const line = rawLy as Record<string, unknown>;
        const time = Number(line.time ?? 0);
        const endTime = Number(line.end_time ?? time + 2500);
        if (
          !Number.isFinite(time) || time < 0 || time > 3600000 ||
          !Number.isFinite(endTime) || endTime < time || endTime > 3660000 ||
          (line.text !== undefined && line.text !== null && typeof line.text !== "string") ||
          (line.sub_text !== undefined && line.sub_text !== null && typeof line.sub_text !== "string")
        ) {
          throw new Error(`Invalid lyric entry in '${chartFile}'.`);
        }
      }
    }

    const kbNotes = Array.isArray(chartJson.keyboard_notes) ? chartJson.keyboard_notes : [];
    const msNotes = Array.isArray(chartJson.mouse_notes) ? chartJson.mouse_notes : [];
    for (const kn of kbNotes) {
      const n = kn as Record<string, unknown>;
      const time = Number(n.time ?? -1);
      const lane = Number(n.lane ?? -1);
      const dur = Number(n.duration ?? 0);
      if (!Number.isFinite(time) || time < 0 || !Number.isInteger(lane) || lane < 0 || lane > 4 || !Number.isFinite(dur) || dur < 0) {
        throw new Error(`Invalid keyboard note in '${chartFile}'.`);
      }
    }
    for (const mn of msNotes) {
      const n = mn as Record<string, unknown>;
      const time = Number(n.time ?? -1);
      const x = Number(n.x ?? -1);
      const y = Number(n.y ?? -1);
      const dur = Number(n.slider_duration ?? 0);
      if (!Number.isFinite(time) || time < 0 || !Number.isFinite(x) || x < 0 || x > 1 || !Number.isFinite(y) || y < 0 || y > 1 || !Number.isFinite(dur) || dur < 0) {
        throw new Error(`Invalid mouse note in '${chartFile}'.`);
      }
    }

    const noteCount = kbNotes.length + msNotes.length;
    totalNotesAcrossPackage += noteCount;
    minLevel = Math.min(minLevel, level);
    maxLevel = Math.max(maxLevel, level);
    difficulties.push({ name: diffName, level, chartFile, noteCount });
  }

  if (totalNotesAcrossPackage <= 0) {
    throw new Error("Published .sakura package must contain at least 1 playable note.");
  }

  return {
    chartSlug: rawSlug,
    title,
    artist,
    charter,
    description,
    bpm,
    minLevel,
    maxLevel,
    tags,
    difficulties,
    packageSha256: crypto.createHash("sha256").update(zipBuf).digest("hex"),
    contentHash: contentHasher.digest("hex"),
    packageSize: zipBuf.length,
  };
}

const MAX_COVER_BYTES = 8 * 1024 * 1024;
const MAX_PREVIEW_BYTES = 48 * 1024 * 1024;
const FFMPEG_TRANSCODE_THRESHOLD_BYTES = Math.floor(1.5 * 1024 * 1024);

const COVER_FALLBACK_NAMES: ReadonlyArray<string> = [
  "cover.png",
  "cover.jpg",
  "cover.jpeg",
  "cover.webp",
  "bg.png",
  "bg.jpg",
];

const AUDIO_FALLBACK_NAMES: ReadonlyArray<string> = [
  "preview.ogg",
  "music.ogg",
  "audio.ogg",
  "song.ogg",
  "music.mp3",
  "music.wav",
  "music.flac",
  "audio.wav",
];

let cachedFfmpegSupport: boolean | null = null;

function isFfmpegInstalled(): boolean {
  if (process.env.SAKURA_DISABLE_FFMPEG === "1") return false;
  if (cachedFfmpegSupport !== null) return cachedFfmpegSupport;
  try {
    const res = spawnSync("ffmpeg", ["-version"], {
      timeout: 3000,
      windowsHide: true,
      stdio: ["ignore", "pipe", "ignore"],
    });
    cachedFfmpegSupport = res.status === 0;
  } catch {
    cachedFfmpegSupport = false;
  }
  return cachedFfmpegSupport;
}

function computeMediaETag(buf: Buffer): string {
  const sha256Hex = crypto.createHash("sha256").update(buf).digest("hex");
  return `"${sha256Hex.slice(0, 32)}"`;
}

function detectCoverMagic(buf: Buffer): { mimeType: string; extension: string } | null {
  if (buf.length >= 4 && buf[0] === 0x89 && buf[1] === 0x50 && buf[2] === 0x4e && buf[3] === 0x47) {
    return { mimeType: "image/png", extension: ".png" };
  }
  if (buf.length >= 3 && buf[0] === 0xff && buf[1] === 0xd8 && buf[2] === 0xff) {
    return { mimeType: "image/jpeg", extension: ".jpg" };
  }
  if (
    buf.length >= 12 &&
    buf.subarray(0, 4).toString("ascii") === "RIFF" &&
    buf.subarray(8, 12).toString("ascii") === "WEBP"
  ) {
    return { mimeType: "image/webp", extension: ".webp" };
  }
  return null;
}

function detectAudioMagic(buf: Buffer): { mimeType: string; extension: string } | null {
  if (buf.length >= 4 && buf[0] === 0x4f && buf[1] === 0x67 && buf[2] === 0x67 && buf[3] === 0x53) {
    return { mimeType: "audio/ogg", extension: ".ogg" };
  }
  if (
    buf.length >= 12 &&
    buf.subarray(0, 4).toString("ascii") === "RIFF" &&
    buf.subarray(8, 12).toString("ascii") === "WAVE"
  ) {
    return { mimeType: "audio/wav", extension: ".wav" };
  }
  if (buf.length >= 4 && buf[0] === 0x66 && buf[1] === 0x4c && buf[2] === 0x61 && buf[3] === 0x43) {
    return { mimeType: "audio/flac", extension: ".flac" };
  }
  if (buf.length >= 3 && buf[0] === 0x49 && buf[1] === 0x44 && buf[2] === 0x33) {
    return { mimeType: "audio/mpeg", extension: ".mp3" };
  }
  if (
    buf.length >= 2 &&
    buf[0] === 0xff &&
    (buf[1] === 0xfb ||
      buf[1] === 0xf3 ||
      buf[1] === 0xf2 ||
      buf[1] === 0xfa ||
      ((buf[1] & 0xe0) === 0xe0 && ((buf[1] >> 3) & 0x03) !== 0x01 && ((buf[1] >> 1) & 0x03) !== 0x00))
  ) {
    return { mimeType: "audio/mpeg", extension: ".mp3" };
  }
  return null;
}

function tryTranscodeLargeAudioPreview(audioBuf: Buffer, previewStartMs: number): Buffer | null {
  if (audioBuf.length <= FFMPEG_TRANSCODE_THRESHOLD_BYTES || !isFfmpegInstalled()) {
    return null;
  }
  const startSec = (Math.max(0, previewStartMs) / 1000).toFixed(3);
  try {
    const res = spawnSync(
      "ffmpeg",
      [
        "-hide_banner",
        "-loglevel",
        "error",
        "-ss",
        startSec,
        "-i",
        "pipe:0",
        "-t",
        "22",
        "-vn",
        "-ac",
        "2",
        "-ar",
        "44100",
        "-af",
        "afade=t=in:st=0:d=0.35,afade=t=out:st=21.65:d=0.35",
        "-c:a",
        "libvorbis",
        "-q:a",
        "4",
        "-f",
        "ogg",
        "pipe:1",
      ],
      {
        input: audioBuf,
        maxBuffer: 16 * 1024 * 1024,
        timeout: 15000,
        windowsHide: true,
      }
    );
    if (res.status === 0 && Buffer.isBuffer(res.stdout) && res.stdout.length >= 4) {
      const detected = detectAudioMagic(res.stdout);
      if (detected?.extension === ".ogg" && res.stdout.length <= MAX_PREVIEW_BYTES) {
        return res.stdout;
      }
    }
  } catch {
    // Fall back deterministically to the raw extracted audio buffer
  }
  return null;
}

export function extractSakuraMediaAssets(zipBuf: Buffer): ExtractedSakuraMedia {
  const entries = extractZipEntries(zipBuf, 96 * 1024 * 1024);
  const lowerMap = new Map<string, Buffer>();
  for (const [k, v] of entries.entries()) {
    const lower = k.toLowerCase();
    if (!lowerMap.has(lower)) {
      lowerMap.set(lower, v);
    }
  }

  let prefix = "";
  if (!entries.has("info.json")) {
    for (const key of entries.keys()) {
      if (key.endsWith("/info.json")) {
        prefix = key.slice(0, key.length - "info.json".length);
        break;
      }
    }
  }

  let info: Record<string, unknown> = {};
  const infoRaw = entries.get(`${prefix}info.json`) ?? lowerMap.get(`${prefix}info.json`.toLowerCase());
  if (infoRaw) {
    try {
      const parsed = JSON.parse(infoRaw.toString("utf8"));
      if (parsed && typeof parsed === "object" && !Array.isArray(parsed)) {
        info = parsed as Record<string, unknown>;
      }
    } catch {
      info = {};
    }
  }

  const rawPreviewStart =
    info.preview_start_ms ?? info.previewStartMs ?? info.preview_time_ms ?? info.previewTimeMs ?? 0;
  const parsedPreviewStart = Number(rawPreviewStart);
  const previewStartMs =
    Number.isFinite(parsedPreviewStart) && parsedPreviewStart >= 0
      ? Math.min(3_600_000, Math.trunc(parsedPreviewStart))
      : 0;

  const collectCandidateBuffers = (
    explicitValues: ReadonlyArray<unknown>,
    fallbackNames: ReadonlyArray<string>
  ): Buffer[] => {
    const candidatePaths: string[] = [];
    const addRelCandidate = (rawRel: string) => {
      let cleaned = rawRel.trim().replace(/\\/g, "/");
      if (cleaned.startsWith("./")) cleaned = cleaned.slice(2);
      if (!cleaned || !isSafeArchivePath(cleaned)) return;
      if (prefix) {
        const prefixed = `${prefix}${cleaned}`;
        if (isSafeArchivePath(prefixed)) candidatePaths.push(prefixed);
      }
      candidatePaths.push(cleaned);
    };

    for (const raw of explicitValues) {
      if (typeof raw === "string" && raw.trim().length > 0) {
        addRelCandidate(raw);
      }
    }
    for (const fb of fallbackNames) {
      addRelCandidate(fb);
    }

    const seen = new Set<string>();
    const out: Buffer[] = [];
    for (const p of candidatePaths) {
      const keyLower = p.toLowerCase();
      if (seen.has(keyLower)) continue;
      seen.add(keyLower);
      const found = entries.get(p) ?? lowerMap.get(keyLower);
      if (found) out.push(found);
    }
    return out;
  };

  let cover: ExtractedMediaAsset | null = null;
  const coverCandidates = collectCandidateBuffers(
    [info.cover, info.cover_image, info.coverImage, info.background],
    COVER_FALLBACK_NAMES
  );
  for (const buf of coverCandidates) {
    if (buf.length === 0 || buf.length > MAX_COVER_BYTES) continue;
    const magic = detectCoverMagic(buf);
    if (!magic) continue;
    cover = {
      buffer: buf,
      mimeType: magic.mimeType,
      extension: magic.extension,
      etag: computeMediaETag(buf),
    };
    break;
  }

  let preview: ExtractedMediaAsset | null = null;
  const audioCandidates = collectCandidateBuffers(
    [info.preview_file, info.previewFile, info.preview, info.music, info.audio],
    AUDIO_FALLBACK_NAMES
  );
  for (const buf of audioCandidates) {
    if (buf.length === 0 || buf.length > MAX_PREVIEW_BYTES) continue;
    const magic = detectAudioMagic(buf);
    if (!magic) continue;
    const transcoded = tryTranscodeLargeAudioPreview(buf, previewStartMs);
    if (transcoded) {
      preview = {
        buffer: transcoded,
        mimeType: "audio/ogg",
        extension: ".ogg",
        etag: computeMediaETag(transcoded),
      };
    } else {
      preview = {
        buffer: buf,
        mimeType: magic.mimeType,
        extension: magic.extension,
        etag: computeMediaETag(buf),
      };
    }
    break;
  }

  return {
    cover,
    preview,
    previewStartMs,
  };
}

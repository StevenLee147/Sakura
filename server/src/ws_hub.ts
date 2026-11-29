import crypto from "node:crypto";
import type http from "node:http";
import type { Duplex } from "node:stream";
import { serializeArenaRoom } from "./app.js";
import { verifyJwt } from "./auth.js";
import type { ArenaRoomRecord, IStorageAdapter } from "./storage/types.js";

export const WS_MAGIC_GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
export const MAX_WS_PAYLOAD_BYTES = 65536;
export const LIVE_SCORE_THROTTLE_MS = 250;
export const WS_DISCONNECT_GRACE_MS = 5000;

const EMPTY_BUFFER = Buffer.alloc(0);

export type ArenaWsEventType =
  | "arena.room_state"
  | "arena.match_start"
  | "arena.live_standings"
  | "arena.chat_message";

export interface ArenaWsNotifyOptions {
  finishedEvent?: boolean;
}

export interface ArenaWsHub {
  attach(server: {
    on(
      event: "upgrade",
      listener: (req: http.IncomingMessage, socket: Duplex, head: Buffer) => void
    ): unknown;
  }): void;
  notifyRoomUpdated(
    room: ArenaRoomRecord,
    eventType?: ArenaWsEventType,
    options?: ArenaWsNotifyOptions
  ): void;
  close(): void;
}

export interface CreateArenaWsHubOptions {
  storage: IStorageAdapter;
  jwtSecret: string;
  nowProvider?: () => number;
  liveScoreThrottleMs?: number;
  disconnectGraceMs?: number;
}

interface WsClientSession {
  socket: Duplex;
  userId: string;
  username: string;
  subscribedRooms: Set<string>;
  rxBuffer: Buffer;
  fragmenting: boolean;
  fragments: Buffer[];
  fragmentBytes: number;
  closed: boolean;
  cleanedUp: boolean;
}

export function encodeWsFrame(opcode: number, payload: Buffer = EMPTY_BUFFER): Buffer {
  const finAndOp = 0x80 | (opcode & 0x0f);
  const len = payload.length;
  let header: Buffer;
  if (len < 126) {
    header = Buffer.allocUnsafe(2);
    header[0] = finAndOp;
    header[1] = len;
  } else if (len <= 0xffff) {
    header = Buffer.allocUnsafe(4);
    header[0] = finAndOp;
    header[1] = 126;
    header.writeUInt16BE(len, 2);
  } else {
    header = Buffer.allocUnsafe(10);
    header[0] = finAndOp;
    header[1] = 127;
    header.writeBigUInt64BE(BigInt(len), 2);
  }
  return len === 0 ? header : Buffer.concat([header, payload], header.length + len);
}

export function encodeWsCloseFrame(code = 1000, reason = ""): Buffer {
  const reasonBuf = reason ? Buffer.from(reason, "utf8").subarray(0, 123) : EMPTY_BUFFER;
  const payload = Buffer.allocUnsafe(2 + reasonBuf.length);
  payload.writeUInt16BE(code, 0);
  if (reasonBuf.length > 0) {
    reasonBuf.copy(payload, 2);
  }
  return encodeWsFrame(0x8, payload);
}

function extractUpgradeToken(req: http.IncomingMessage, parsedUrl: URL): string | null {
  const rawAuth = req.headers.authorization;
  if (typeof rawAuth === "string") {
    const m = /^Bearer\s+(.+)$/i.exec(rawAuth.trim());
    if (m && m[1].trim().length > 0) {
      return m[1].trim();
    }
  }
  const queryToken = parsedUrl.searchParams.get("token")?.trim();
  if (queryToken && queryToken.length > 0) {
    return queryToken;
  }
  return null;
}

function normalizeRoomCode(raw: unknown): string {
  return typeof raw === "string" ? raw.trim().toUpperCase() : String(raw ?? "").trim().toUpperCase();
}

function classifyArenaErrorCode(msg: string): string {
  const lower = msg.toLowerCase();
  if (lower.includes("not found")) return "not_found";
  if (lower.includes("only the room host") || lower.includes("not joined")) return "forbidden";
  if (lower.includes("cooldown") || lower.includes("rate limit")) return "cooldown";
  if (lower.includes("already playing") || lower.includes("room is full")) return "conflict";
  return "arena_error";
}

export function createArenaWsHub(options: CreateArenaWsHubOptions): ArenaWsHub {
  const { storage, jwtSecret } = options;
  const nowMs = options.nowProvider ?? (() => Date.now());
  const throttleMs = options.liveScoreThrottleMs ?? LIVE_SCORE_THROTTLE_MS;
  const disconnectGraceMs = options.disconnectGraceMs ?? WS_DISCONNECT_GRACE_MS;

  const clients = new Set<WsClientSession>();
  const roomSubscribers = new Map<string, Set<WsClientSession>>();
  const liveScoreTimers = new Map<string, ReturnType<typeof setTimeout>>();
  const latestThrottledRooms = new Map<string, ArenaRoomRecord>();
  const pendingLiveScoreCallers = new Map<string, Set<WsClientSession>>();
  const disconnectTimers = new Map<string, ReturnType<typeof setTimeout>>();
  const socketCleanupTimers = new Set<ReturnType<typeof setTimeout>>();
  let hubClosed = false;

  const lookupArenaRoom = (normCode: string, callerUserId?: string): ArenaRoomRecord | null => {
    const nowSec = Math.floor(nowMs() / 1000);
    if (typeof storage.getArenaRoomState === "function") {
      return storage.getArenaRoomState(normCode, callerUserId, nowSec);
    }
    const legacy = storage as IStorageAdapter & {
      getArenaRoom?: (code: string) => ArenaRoomRecord | null;
    };
    if (typeof legacy.getArenaRoom === "function") {
      return legacy.getArenaRoom(normCode);
    }
    return null;
  };

  const cancelDisconnectTimer = (normCode: string, userId: string): void => {
    const key = `${normCode}:${userId}`;
    const timer = disconnectTimers.get(key);
    if (timer !== undefined) {
      clearTimeout(timer);
      disconnectTimers.delete(key);
    }
  };

  const clearLiveScoreThrottle = (normCode: string): void => {
    const timer = liveScoreTimers.get(normCode);
    if (timer !== undefined) {
      clearTimeout(timer);
      liveScoreTimers.delete(normCode);
    }
    latestThrottledRooms.delete(normCode);
    pendingLiveScoreCallers.delete(normCode);
  };

  const hasActiveUserSubscription = (normCode: string, userId: string): boolean => {
    const subs = roomSubscribers.get(normCode);
    if (!subs) return false;
    for (const c of subs) {
      if (!c.closed && c.userId === userId) {
        return true;
      }
    }
    return false;
  };

  const sendFrame = (client: WsClientSession, frame: Buffer): void => {
    if (client.closed || client.socket.destroyed || !client.socket.writable) return;
    try {
      client.socket.write(frame);
    } catch {
      cleanupClient(client, true);
    }
  };

  const sendJson = (client: WsClientSession, payload: unknown): void => {
    if (client.closed) return;
    const frame = encodeWsFrame(0x1, Buffer.from(JSON.stringify(payload), "utf8"));
    sendFrame(client, frame);
  };

  const broadcastRoomPayload = (
    normCode: string,
    payload: unknown,
    callerIfUnsubscribed?: WsClientSession,
    extraTargets?: Iterable<WsClientSession>
  ): void => {
    const subs = roomSubscribers.get(normCode);
    const callerNeedsDirect =
      callerIfUnsubscribed !== undefined &&
      !callerIfUnsubscribed.closed &&
      (!subs || !subs.has(callerIfUnsubscribed));

    if ((!subs || subs.size === 0) && !callerNeedsDirect && !extraTargets) {
      return;
    }

    const frame = encodeWsFrame(0x1, Buffer.from(JSON.stringify(payload), "utf8"));
    const sent = new Set<WsClientSession>();
    if (subs) {
      for (const subscriber of subs) {
        if (!subscriber.closed) {
          sent.add(subscriber);
          sendFrame(subscriber, frame);
        }
      }
    }
    if (callerNeedsDirect && callerIfUnsubscribed && !sent.has(callerIfUnsubscribed)) {
      sent.add(callerIfUnsubscribed);
      sendFrame(callerIfUnsubscribed, frame);
    }
    if (extraTargets) {
      for (const target of extraTargets) {
        if (!target.closed && !sent.has(target)) {
          sent.add(target);
          sendFrame(target, frame);
        }
      }
    }
  };

  const scheduleDisconnectGrace = (normCode: string, userId: string): void => {
    if (hubClosed || hasActiveUserSubscription(normCode, userId)) return;
    cancelDisconnectTimer(normCode, userId);
    const key = `${normCode}:${userId}`;
    const timer = setTimeout(() => {
      disconnectTimers.delete(key);
      if (hubClosed || hasActiveUserSubscription(normCode, userId)) return;
      const sqliteLike = storage as IStorageAdapter & {
        db?: {
          prepare(sql: string): {
            get(...args: unknown[]): Record<string, unknown> | undefined;
            run(...args: unknown[]): unknown;
          };
        };
      };
      if (!sqliteLike.db) return;
      try {
        const nowSec = Math.floor(nowMs() / 1000);
        const pRow = sqliteLike.db
          .prepare("SELECT connected FROM arena_players WHERE room_code = ? AND user_id = ?")
          .get(normCode, userId);
        if (pRow && Number(pRow.connected ?? 1) !== 0) {
          sqliteLike.db
            .prepare("UPDATE arena_players SET connected = 0 WHERE room_code = ? AND user_id = ?")
            .run(normCode, userId);
          sqliteLike.db
            .prepare("UPDATE arena_rooms SET revision = revision + 1, updated_at = ? WHERE code = ?")
            .run(nowSec, normCode);
          const updatedRoom = lookupArenaRoom(normCode, undefined);
          if (updatedRoom) {
            broadcastRoomPayload(normCode, {
              type: "arena.room_state",
              code: updatedRoom.code,
              room: serializeArenaRoom(updatedRoom),
              server_ts_ms: nowMs(),
            });
          }
        }
      } catch {
        // Storage may already be closed during teardown.
      }
    }, disconnectGraceMs);
    timer.unref?.();
    disconnectTimers.set(key, timer);
  };

  const removeClientFromRoom = (
    client: WsClientSession,
    normCode: string,
    triggerGraceTimer: boolean
  ): void => {
    client.subscribedRooms.delete(normCode);
    const subs = roomSubscribers.get(normCode);
    if (subs) {
      subs.delete(client);
      if (subs.size === 0) {
        roomSubscribers.delete(normCode);
      }
    }
    if (triggerGraceTimer) {
      scheduleDisconnectGrace(normCode, client.userId);
    }
  };

  const cleanupClient = (client: WsClientSession, triggerGraceTimer: boolean): void => {
    if (client.cleanedUp) return;
    client.cleanedUp = true;
    client.closed = true;
    client.rxBuffer = EMPTY_BUFFER;
    client.fragments = [];
    client.fragmentBytes = 0;
    clients.delete(client);
    const rooms = Array.from(client.subscribedRooms);
    for (const code of rooms) {
      removeClientFromRoom(client, code, triggerGraceTimer && !hubClosed);
    }
  };

  const flushAndDestroySocket = (socket: Duplex, finalChunk?: string | Buffer): void => {
    let fallbackTimer: ReturnType<typeof setTimeout> | null = setTimeout(() => {
      if (fallbackTimer) {
        socketCleanupTimers.delete(fallbackTimer);
        fallbackTimer = null;
      }
      socket.destroy();
    }, 200);
    fallbackTimer.unref?.();
    socketCleanupTimers.add(fallbackTimer);

    const finish = () => {
      if (fallbackTimer) {
        clearTimeout(fallbackTimer);
        socketCleanupTimers.delete(fallbackTimer);
        fallbackTimer = null;
      }
      socket.destroy();
    };

    try {
      if (finalChunk !== undefined && !socket.destroyed && socket.writable) {
        socket.end(finalChunk, finish);
      } else {
        finish();
      }
    } catch {
      finish();
    }
  };

  const closeClientWithCode = (client: WsClientSession, code: number, reason = ""): void => {
    if (client.closed) return;
    const closeFrame = encodeWsCloseFrame(code, reason);
    cleanupClient(client, true);
    flushAndDestroySocket(client.socket, closeFrame);
  };

  const handleJsonMessage = (client: WsClientSession, rawText: string): void => {
    let parsed: unknown;
    try {
      parsed = JSON.parse(rawText);
    } catch {
      sendJson(client, {
        type: "error",
        code: "invalid_json",
        message: "Invalid JSON message.",
      });
      return;
    }
    if (!parsed || typeof parsed !== "object" || Array.isArray(parsed)) {
      sendJson(client, {
        type: "error",
        code: "invalid_message",
        message: "WebSocket message must be a JSON object.",
      });
      return;
    }

    const msg = parsed as Record<string, unknown>;
    const msgType = typeof msg.type === "string" ? msg.type : "";

    if (msgType === "ping") {
      const clientTsRaw = msg.client_ts_ms ?? msg.clientTsMs ?? 0;
      const clientTsMs =
        typeof clientTsRaw === "number" ? clientTsRaw : Number(clientTsRaw ?? 0);
      sendJson(client, {
        type: "pong",
        client_ts_ms: Number.isFinite(clientTsMs) ? clientTsMs : 0,
        server_ts_ms: nowMs(),
      });
      return;
    }

    if (msgType === "auth.refresh") {
      const token = typeof msg.token === "string" ? msg.token.trim() : "";
      const jwtPayload = token ? verifyJwt(token, jwtSecret) : null;
      const user = jwtPayload ? storage.findUserById(jwtPayload.sub) : null;
      if (!jwtPayload || !user) {
        sendJson(client, {
          type: "error",
          code: "unauthorized",
          req_type: "auth.refresh",
          message: "Invalid or expired token.",
        });
        return;
      }
      client.userId = user.id;
      client.username = user.username;
      sendJson(client, {
        type: "auth.ok",
        user_id: user.id,
      });
      return;
    }

    if (msgType === "arena.unsubscribe") {
      const normCode = normalizeRoomCode(msg.code);
      if (normCode) {
        removeClientFromRoom(client, normCode, false);
      }
      return;
    }

    if (msgType.startsWith("arena.")) {
      try {
        if (msgType === "arena.subscribe") {
          const normCode = normalizeRoomCode(msg.code);
          if (!normCode) {
            throw new Error("Room not found.");
          }
          cancelDisconnectTimer(normCode, client.userId);

          const preRoom = lookupArenaRoom(normCode, undefined);
          const wasDisconnected =
            preRoom?.players.some((p) => p.userId === client.userId && !p.connected) ?? false;

          const room = lookupArenaRoom(normCode, client.userId);
          if (!room) {
            throw new Error("Room not found.");
          }

          let subs = roomSubscribers.get(room.code);
          if (!subs) {
            subs = new Set<WsClientSession>();
            roomSubscribers.set(room.code, subs);
          }
          subs.add(client);
          client.subscribedRooms.add(room.code);

          const stateMsg = {
            type: "arena.room_state",
            code: room.code,
            room: serializeArenaRoom(room),
            server_ts_ms: nowMs(),
          };
          if (wasDisconnected) {
            broadcastRoomPayload(room.code, stateMsg, client);
          } else {
            sendJson(client, stateMsg);
          }
          return;
        }

        if (msgType === "arena.ready") {
          const normCode = normalizeRoomCode(msg.code);
          const startMatch = Boolean(msg.start_match ?? msg.startMatch);
          const ready = msg.ready !== undefined ? Boolean(msg.ready) : startMatch;
          const nowSec = Math.floor(nowMs() / 1000);
          const room = storage.setArenaReady(normCode, client.userId, ready, startMatch, nowSec);
          cancelDisconnectTimer(room.code, client.userId);

          if (room.status === "playing" && startMatch) {
            broadcastRoomPayload(
              room.code,
              {
                type: "arena.match_start",
                code: room.code,
                countdown_ms: 3000,
                server_ts_ms: nowMs(),
                room: serializeArenaRoom(room),
              },
              client
            );
          } else {
            broadcastRoomPayload(
              room.code,
              {
                type: "arena.room_state",
                code: room.code,
                room: serializeArenaRoom(room),
                server_ts_ms: nowMs(),
              },
              client
            );
          }
          return;
        }

        if (msgType === "arena.select_chart") {
          const normCode = normalizeRoomCode(msg.code);
          const chartIdRaw = msg.chart_id ?? msg.chartId;
          const chartTitleRaw = msg.chart_title ?? msg.chartTitle;
          const difficultyRaw = msg.difficulty ?? msg.difficulty_name ?? msg.difficultyName;
          const diffLevelRaw = msg.difficulty_level ?? msg.difficultyLevel;
          const chartHashRaw = msg.chart_hash ?? msg.chartHash;
          const marketChartIdRaw = msg.market_chart_id ?? msg.marketChartId;
          const nowSec = Math.floor(nowMs() / 1000);

          const room = storage.selectArenaChart(
            normCode,
            client.userId,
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
          cancelDisconnectTimer(room.code, client.userId);
          broadcastRoomPayload(
            room.code,
            {
              type: "arena.room_state",
              code: room.code,
              room: serializeArenaRoom(room),
              server_ts_ms: nowMs(),
            },
            client
          );
          return;
        }

        if (msgType === "arena.chat") {
          const normCode = normalizeRoomCode(msg.code);
          const rawPhrase = msg.phrase_id ?? msg.phraseId;
          const tsMs = nowMs();
          const nowSec = Math.floor(tsMs / 1000);
          const room = storage.sendArenaChat(
            normCode,
            client.userId,
            Number(rawPhrase),
            nowSec,
            tsMs
          );
          cancelDisconnectTimer(room.code, client.userId);
          const serialized = serializeArenaRoom(room);
          const latestMessage =
            serialized.messages.length > 0
              ? serialized.messages[serialized.messages.length - 1]
              : null;
          broadcastRoomPayload(
            room.code,
            {
              type: "arena.chat_message",
              code: room.code,
              revision: room.revision,
              message: latestMessage,
              room: serialized,
              server_ts_ms: nowMs(),
            },
            client
          );
          return;
        }

        if (msgType === "arena.live_score") {
          const normCode = normalizeRoomCode(msg.code);
          const scoreRaw = msg.score;
          const accRaw = msg.accuracy;
          const comboRaw = msg.combo;
          const maxComboRaw = msg.max_combo ?? msg.maxCombo;
          const gradeRaw = msg.grade;
          const finRaw = msg.finished ?? msg.is_finished ?? msg.isFinished;

          const score = typeof scoreRaw === "number" ? scoreRaw : Number(scoreRaw ?? -1);
          const accuracy = typeof accRaw === "number" ? accRaw : Number(accRaw ?? 0);
          const combo = typeof comboRaw === "number" ? comboRaw : Number(comboRaw ?? 0);
          const maxCombo =
            maxComboRaw !== undefined
              ? typeof maxComboRaw === "number"
                ? maxComboRaw
                : Number(maxComboRaw)
              : combo;
          const grade = typeof gradeRaw === "string" ? gradeRaw : "D";
          const finished = Boolean(finRaw);
          const nowSec = Math.floor(nowMs() / 1000);

          const room = storage.reportArenaProgress(
            normCode,
            client.userId,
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
          cancelDisconnectTimer(room.code, client.userId);

          if (finished) {
            clearLiveScoreThrottle(room.code);
            broadcastRoomPayload(
              room.code,
              {
                type: "arena.live_standings",
                code: room.code,
                finished_event: true,
                room: serializeArenaRoom(room),
                server_ts_ms: nowMs(),
              },
              client
            );
          } else {
            latestThrottledRooms.set(room.code, room);
            if (!client.subscribedRooms.has(room.code)) {
              let callers = pendingLiveScoreCallers.get(room.code);
              if (!callers) {
                callers = new Set<WsClientSession>();
                pendingLiveScoreCallers.set(room.code, callers);
              }
              callers.add(client);
            }
            if (!liveScoreTimers.has(room.code)) {
              const timer = setTimeout(() => {
                liveScoreTimers.delete(room.code);
                if (hubClosed) return;
                const latestRoom =
                  lookupArenaRoom(room.code, undefined) ??
                  latestThrottledRooms.get(room.code) ??
                  null;
                latestThrottledRooms.delete(room.code);
                const extraCallers = pendingLiveScoreCallers.get(room.code);
                pendingLiveScoreCallers.delete(room.code);
                if (!latestRoom) return;
                broadcastRoomPayload(
                  latestRoom.code,
                  {
                    type: "arena.live_standings",
                    code: latestRoom.code,
                    finished_event: false,
                    room: serializeArenaRoom(latestRoom),
                    server_ts_ms: nowMs(),
                  },
                  undefined,
                  extraCallers
                );
              }, throttleMs);
              timer.unref?.();
              liveScoreTimers.set(room.code, timer);
            }
          }
          return;
        }

        throw new Error(`Unsupported arena message type: ${msgType}`);
      } catch (err) {
        const errMsg = err instanceof Error ? err.message : "Arena WebSocket operation failed.";
        sendJson(client, {
          type: "error",
          code: classifyArenaErrorCode(errMsg),
          req_type: msgType,
          message: errMsg,
        });
        return;
      }
    }

    sendJson(client, {
      type: "error",
      code: "unknown_type",
      req_type: msgType,
      message: `Unsupported message type: ${msgType}`,
    });
  };

  const handleDecodedFrame = (
    client: WsClientSession,
    fin: boolean,
    opcode: number,
    payload: Buffer
  ): void => {
    if (opcode === 0x9) {
      sendFrame(client, encodeWsFrame(0x0a, payload));
      return;
    }
    if (opcode === 0x0a) {
      return;
    }
    if (opcode === 0x8) {
      let replyCode = 1000;
      if (payload.length >= 2) {
        const code = payload.readUInt16BE(0);
        if (
          (code >= 1000 && code <= 1014 && code !== 1004 && code !== 1005 && code !== 1006) ||
          (code >= 3000 && code <= 4999)
        ) {
          replyCode = code;
        }
      }
      closeClientWithCode(client, replyCode);
      return;
    }
    if (opcode === 0x1) {
      if (client.fragmenting) {
        closeClientWithCode(client, 1002, "Nested fragmented frame");
        return;
      }
      if (fin) {
        handleJsonMessage(client, payload.toString("utf8"));
      } else {
        client.fragmenting = true;
        client.fragments = [payload];
        client.fragmentBytes = payload.length;
      }
      return;
    }
    if (opcode === 0x0) {
      if (!client.fragmenting) {
        closeClientWithCode(client, 1002, "Unexpected continuation frame");
        return;
      }
      if (client.fragmentBytes + payload.length > MAX_WS_PAYLOAD_BYTES) {
        closeClientWithCode(client, 1009, "Message exceeds 65536 bytes");
        return;
      }
      client.fragments.push(payload);
      client.fragmentBytes += payload.length;
      if (fin) {
        const text = Buffer.concat(client.fragments, client.fragmentBytes).toString("utf8");
        client.fragmenting = false;
        client.fragments = [];
        client.fragmentBytes = 0;
        handleJsonMessage(client, text);
      }
      return;
    }

    closeClientWithCode(client, 1003, "Unsupported WebSocket opcode");
  };

  const appendAndProcessData = (client: WsClientSession, chunk: Buffer): void => {
    if (client.closed || chunk.length === 0) return;
    client.rxBuffer =
      client.rxBuffer.length === 0
        ? Buffer.from(chunk)
        : Buffer.concat([client.rxBuffer, chunk], client.rxBuffer.length + chunk.length);

    while (!client.closed && client.rxBuffer.length >= 2) {
      const buf = client.rxBuffer;
      const byte0 = buf[0];
      const byte1 = buf[1];
      const fin = (byte0 & 0x80) !== 0;
      const rsv = byte0 & 0x70;
      const opcode = byte0 & 0x0f;
      const masked = (byte1 & 0x80) !== 0;

      if (rsv !== 0) {
        closeClientWithCode(client, 1002, "RSV bits not supported");
        return;
      }

      let payloadLen = byte1 & 0x7f;
      let headerLen = 2;
      if (payloadLen === 126) {
        if (buf.length < 4) break;
        payloadLen = buf.readUInt16BE(2);
        headerLen = 4;
      } else if (payloadLen === 127) {
        if (buf.length < 10) break;
        const high = buf.readUInt32BE(2);
        const low = buf.readUInt32BE(6);
        if (high !== 0 || low > MAX_WS_PAYLOAD_BYTES) {
          closeClientWithCode(client, 1009, "Payload exceeds 65536 bytes");
          return;
        }
        payloadLen = low;
        headerLen = 10;
      }

      if (payloadLen > MAX_WS_PAYLOAD_BYTES) {
        closeClientWithCode(client, 1009, "Payload exceeds 65536 bytes");
        return;
      }

      if (opcode >= 0x8 && (!fin || payloadLen > 125)) {
        closeClientWithCode(client, 1002, "Invalid control frame");
        return;
      }

      const maskLen = masked ? 4 : 0;
      const totalFrameLen = headerLen + maskLen + payloadLen;
      if (buf.length < totalFrameLen) {
        break;
      }

      const payloadOffset = headerLen + maskLen;
      let payload: Buffer;
      if (masked) {
        const m0 = buf[headerLen];
        const m1 = buf[headerLen + 1];
        const m2 = buf[headerLen + 2];
        const m3 = buf[headerLen + 3];
        payload = Buffer.allocUnsafe(payloadLen);
        for (let i = 0; i < payloadLen; i++) {
          const maskByte = (i & 3) === 0 ? m0 : (i & 3) === 1 ? m1 : (i & 3) === 2 ? m2 : m3;
          payload[i] = buf[payloadOffset + i] ^ maskByte;
        }
      } else {
        payload = Buffer.from(buf.subarray(payloadOffset, payloadOffset + payloadLen));
      }

      client.rxBuffer =
        totalFrameLen === buf.length ? EMPTY_BUFFER : Buffer.from(buf.subarray(totalFrameLen));

      handleDecodedFrame(client, fin, opcode, payload);
    }
  };

  const rejectHttpUpgrade = (socket: Duplex, statusLine: string): void => {
    const response = `${statusLine}\r\nContent-Length: 0\r\nConnection: close\r\n\r\n`;
    flushAndDestroySocket(socket, response);
  };

  const handleUpgrade = (req: http.IncomingMessage, socket: Duplex, head: Buffer): void => {
    socket.on("error", () => {
      // Prevent unhandled socket errors on abrupt peer disconnects.
    });

    if (hubClosed) {
      rejectHttpUpgrade(socket, "HTTP/1.1 503 Service Unavailable");
      return;
    }

    let parsedUrl: URL;
    try {
      parsedUrl = new URL(req.url || "/", "http://localhost");
    } catch {
      rejectHttpUpgrade(socket, "HTTP/1.1 400 Bad Request");
      return;
    }

    if (parsedUrl.pathname !== "/api/v1/ws") {
      rejectHttpUpgrade(socket, "HTTP/1.1 404 Not Found");
      return;
    }

    const token = extractUpgradeToken(req, parsedUrl);
    const jwtPayload = token ? verifyJwt(token, jwtSecret) : null;
    const user = jwtPayload ? storage.findUserById(jwtPayload.sub) : null;
    if (!jwtPayload || !user) {
      rejectHttpUpgrade(socket, "HTTP/1.1 401 Unauthorized");
      return;
    }

    const upgradeHeader = String(req.headers.upgrade || "").trim().toLowerCase();
    const secKeyRaw = req.headers["sec-websocket-key"];
    const secKey = typeof secKeyRaw === "string" ? secKeyRaw.trim() : "";
    if (upgradeHeader !== "websocket" || !secKey) {
      rejectHttpUpgrade(socket, "HTTP/1.1 400 Bad Request");
      return;
    }

    const accept = crypto
      .createHash("sha1")
      .update(secKey + WS_MAGIC_GUID, "utf8")
      .digest("base64");

    (socket as Duplex & { setNoDelay?: (noDelay?: boolean) => void }).setNoDelay?.(true);
    socket.write(
      "HTTP/1.1 101 Switching Protocols\r\n" +
        "Upgrade: websocket\r\n" +
        "Connection: Upgrade\r\n" +
        `Sec-WebSocket-Accept: ${accept}\r\n\r\n`
    );

    const session: WsClientSession = {
      socket,
      userId: user.id,
      username: user.username,
      subscribedRooms: new Set<string>(),
      rxBuffer: EMPTY_BUFFER,
      fragmenting: false,
      fragments: [],
      fragmentBytes: 0,
      closed: false,
      cleanedUp: false,
    };
    clients.add(session);

    socket.on("data", (chunk: Buffer | string) => {
      const buf = typeof chunk === "string" ? Buffer.from(chunk, "utf8") : chunk;
      appendAndProcessData(session, buf);
    });
    socket.on("end", () => {
      cleanupClient(session, true);
      socket.destroy();
    });
    socket.on("close", () => {
      cleanupClient(session, true);
    });
    socket.on("error", () => {
      cleanupClient(session, true);
    });

    if (head && head.length > 0) {
      appendAndProcessData(session, head);
    }
  };

  return {
    attach(server) {
      server.on("upgrade", handleUpgrade);
    },

    notifyRoomUpdated(
      room: ArenaRoomRecord,
      eventType: ArenaWsEventType = "arena.room_state",
      notifyOptions?: ArenaWsNotifyOptions
    ) {
      if (hubClosed) return;
      const normCode = normalizeRoomCode(room.code);
      if (!normCode) return;

      for (const p of room.players) {
        if (p.connected) {
          cancelDisconnectTimer(normCode, p.userId);
        }
      }

      const serialized = serializeArenaRoom(room);
      const ts = nowMs();

      if (eventType === "arena.match_start") {
        broadcastRoomPayload(normCode, {
          type: "arena.match_start",
          code: room.code,
          countdown_ms: 3000,
          server_ts_ms: ts,
          room: serialized,
        });
        return;
      }

      if (eventType === "arena.live_standings") {
        const finishedEvent = notifyOptions?.finishedEvent ?? room.status === "finished";
        if (finishedEvent) {
          clearLiveScoreThrottle(normCode);
        }
        broadcastRoomPayload(normCode, {
          type: "arena.live_standings",
          code: room.code,
          finished_event: finishedEvent,
          room: serialized,
          server_ts_ms: ts,
        });
        return;
      }

      if (eventType === "arena.chat_message") {
        const latestMessage =
          serialized.messages.length > 0
            ? serialized.messages[serialized.messages.length - 1]
            : null;
        broadcastRoomPayload(normCode, {
          type: "arena.chat_message",
          code: room.code,
          revision: room.revision,
          message: latestMessage,
          room: serialized,
          server_ts_ms: ts,
        });
        return;
      }

      broadcastRoomPayload(normCode, {
        type: "arena.room_state",
        code: room.code,
        room: serialized,
        server_ts_ms: ts,
      });
    },

    close() {
      hubClosed = true;
      for (const timer of liveScoreTimers.values()) {
        clearTimeout(timer);
      }
      liveScoreTimers.clear();
      latestThrottledRooms.clear();
      pendingLiveScoreCallers.clear();

      for (const timer of disconnectTimers.values()) {
        clearTimeout(timer);
      }
      disconnectTimers.clear();

      for (const timer of socketCleanupTimers) {
        clearTimeout(timer);
      }
      socketCleanupTimers.clear();

      for (const client of Array.from(clients)) {
        client.cleanedUp = true;
        client.closed = true;
        client.subscribedRooms.clear();
        try {
          if (!client.socket.destroyed && client.socket.writable) {
            client.socket.write(encodeWsCloseFrame(1001, "Server shutting down"));
          }
        } catch {
          // Ignore write errors during shutdown.
        }
        client.socket.destroy();
      }
      clients.clear();
      roomSubscribers.clear();
    },
  };
}

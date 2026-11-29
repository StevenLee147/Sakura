import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";
import { serve } from "@hono/node-server";
import { createApp } from "./app.js";
import { createStorageFromEnv } from "./storage/index.js";
import { createArenaWsHub } from "./ws_hub.js";

const dirname = path.dirname(fileURLToPath(import.meta.url));

export function readJwtSecretFromEnvFile(envFilePath: string): string | undefined {
  try {
    if (!fs.existsSync(envFilePath)) return undefined;
    const content = fs.readFileSync(envFilePath, "utf8");
    let resolved: string | undefined;
    for (const rawLine of content.split(/\r?\n/)) {
      const trimmed = rawLine.trim();
      if (!trimmed || trimmed.startsWith("#")) continue;
      const normalized = trimmed.replace(/^export\s+/, "");
      const match = /^SAKURA_JWT_SECRET\s*=\s*(.*)$/.exec(normalized);
      if (!match) continue;
      let val = match[1].trim();
      if ((val.startsWith('"') && val.endsWith('"')) || (val.startsWith("'") && val.endsWith("'"))) {
        val = val.slice(1, -1).trim();
      } else {
        const commentIdx = val.indexOf(" #");
        if (commentIdx >= 0) val = val.slice(0, commentIdx).trim();
      }
      if (val.length > 0) {
        resolved = val;
      }
    }
    return resolved;
  } catch {
    return undefined;
  }
}

export function resolveJwtSecret(
  env: NodeJS.ProcessEnv = process.env,
  baseDir: string = dirname
): string {
  const direct = env.SAKURA_JWT_SECRET?.trim();
  if (direct) return direct;

  const dataDir = env.SAKURA_SERVER_DATA_DIR?.trim();
  if (dataDir) {
    const fromDataDir = readJwtSecretFromEnvFile(path.join(path.resolve(dataDir), ".env"));
    if (fromDataDir) return fromDataDir;
  }

  const fromRootEnv = readJwtSecretFromEnvFile(path.resolve(baseDir, "../.env"));
  if (fromRootEnv) return fromRootEnv;

  return "sakura-local-dev-jwt-secret";
}

function readPackageVersion(): string | undefined {
  try {
    const pkgPath = path.resolve(dirname, "../package.json");
    const pkg = JSON.parse(fs.readFileSync(pkgPath, "utf8")) as { version?: string };
    if (pkg.version) {
      return pkg.version.startsWith("v") ? pkg.version : "v" + pkg.version;
    }
  } catch {}
  return undefined;
}

if (!process.env.NODE_TEST_CONTEXT) {
  const port = Number(process.env.PORT || "233");
  const jwtSecret = resolveJwtSecret();
  const storage = createStorageFromEnv();
  const wsHub = createArenaWsHub({ storage, jwtSecret });
  const app = createApp({ storage, jwtSecret, serverVersion: readPackageVersion(), wsHub });

  const server = serve(
    {
      fetch: app.fetch,
      port,
      hostname: process.env.HOST || "0.0.0.0",
    },
    (info) => {
      console.log(`[sakura-server] listening on http://${info.address}:${info.port} (mode=${storage.mode})`);
    }
  );
  wsHub.attach(server);

  const shutdown = () => {
    wsHub.close();
    server.close(() => {
      storage.close();
      process.exit(0);
    });
  };

  process.on("SIGINT", shutdown);
  process.on("SIGTERM", shutdown);
}

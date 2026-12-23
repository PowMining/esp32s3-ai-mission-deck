/**
 * Zorin AI Mission Deck — Cloudflare Worker Remote Relay (Durable Objects)
 *
 * Allows ESP32-S3 + Mimo 720s to monitor & control ANY remote server (Zorin, Mac, VPS)
 * from anywhere over HTTPS without port-forwarding or VPN.
 *
 * Security:
 *   Set RELAY_API_TOKEN via `wrangler secret put RELAY_API_TOKEN` (optional for dev).
 *   Clients pass `Authorization: Bearer <token>` or `X-Deck-Token: <token>`.
 *
 * Endpoints (per server/device ID):
 *   POST /api/deck/:id/telemetry         <- Server mini-service pushes JSON snapshot
 *   GET  /api/deck/:id/telemetry         -> ESP32-S3 polls latest snapshot
 *   POST /api/deck/:id/action            <- ESP32-S3 sends Approve / Reject / Stop touch action
 *   GET  /api/deck/:id/actions?since=N   -> Server mini-service polls pending actions
 *   GET  /api/health                     -> Health check
 */

export interface Env {
  DECK_HUB: DurableObjectNamespace;
  RELAY_API_TOKEN?: string;
}

interface ActionItem {
  seq: number;
  agent_id: string;
  source: string;
  approval_id: string;
  action: string;
  payload: string;
  ts: number;
}

function corsHeaders(): Record<string, string> {
  return {
    'Access-Control-Allow-Origin': '*',
    'Access-Control-Allow-Methods': 'GET, POST, OPTIONS',
    'Access-Control-Allow-Headers': 'Content-Type, Authorization, X-Deck-Token',
    'Cache-Control': 'no-store',
  };
}

function jsonResp(data: unknown, status = 200): Response {
  return new Response(JSON.stringify(data), {
    status,
    headers: { 'Content-Type': 'application/json; charset=utf-8', ...corsHeaders() },
  });
}

function checkAuth(req: Request, env: Env): boolean {
  const expected = env.RELAY_API_TOKEN?.trim();
  if (!expected) return true; // Open mode if secret not configured yet
  const auth = req.headers.get('Authorization') || '';
  const bearer = auth.startsWith('Bearer ') ? auth.slice(7).trim() : '';
  const hdr = (req.headers.get('X-Deck-Token') || '').trim();
  return bearer === expected || hdr === expected;
}

export class DeckHub {
  private state: DurableObjectState;
  private latestTelemetry: Record<string, unknown> | null = null;
  private lastTelemetryTs = 0;
  private actions: ActionItem[] = [];
  private actionSeq = 0;

  constructor(state: DurableObjectState) {
    this.state = state;
  }

  async fetch(req: Request): Promise<Response> {
    const url = new URL(req.url);
    const subpath = url.pathname;

    if (req.method === 'POST' && subpath === '/telemetry') {
      try {
        const body = (await req.json()) as Record<string, unknown>;
        this.latestTelemetry = body;
        this.lastTelemetryTs = Date.now();
        return jsonResp({ ok: true, ts: this.lastTelemetryTs, latest_action_seq: this.actionSeq });
      } catch {
        return jsonResp({ ok: false, error: 'Invalid JSON' }, 400);
      }
    }

    if (req.method === 'GET' && subpath === '/telemetry') {
      const ageMs = this.lastTelemetryTs ? Date.now() - this.lastTelemetryTs : 999999;
      return jsonResp({
        ok: true,
        online: this.latestTelemetry !== null && ageMs < 20000,
        age_ms: ageMs,
        telemetry: this.latestTelemetry,
      });
    }

    if (req.method === 'POST' && subpath === '/action') {
      try {
        const body = (await req.json()) as Partial<ActionItem>;
        this.actionSeq += 1;
        const item: ActionItem = {
          seq: this.actionSeq,
          agent_id: String(body.agent_id || ''),
          source: String(body.source || ''),
          approval_id: String(body.approval_id || ''),
          action: String(body.action || 'ping'),
          payload: String(body.payload || ''),
          ts: Date.now(),
        };
        this.actions.push(item);
        if (this.actions.length > 32) this.actions.shift();
        return jsonResp({ ok: true, seq: item.seq });
      } catch {
        return jsonResp({ ok: false, error: 'Invalid JSON' }, 400);
      }
    }

    if (req.method === 'GET' && subpath === '/actions') {
      const since = Number(url.searchParams.get('since') || '0') || 0;
      const pending = this.actions.filter((a) => a.seq > since);
      return jsonResp({
        ok: true,
        latest_seq: this.actionSeq,
        actions: pending,
      });
    }

    return jsonResp({ ok: false, error: 'Not found' }, 404);
  }
}

export default {
  async fetch(req: Request, env: Env): Promise<Response> {
    if (req.method === 'OPTIONS') {
      return new Response(null, { status: 204, headers: corsHeaders() });
    }

    const url = new URL(req.url);
    if (url.pathname === '/api/health' || url.pathname === '/') {
      return jsonResp({
        ok: true,
        service: 'zorin-mission-deck-relay',
        version: '2.0.0',
        auth_required: Boolean(env.RELAY_API_TOKEN?.trim()),
      });
    }

    if (!checkAuth(req, env)) {
      return jsonResp({ ok: false, error: 'Unauthorized' }, 401);
    }

    // Route: /api/deck/:deviceId/(telemetry|action|actions)
    const m = url.pathname.match(/^\/api\/deck\/([a-zA-Z0-9_-]{1,48})(\/(?:telemetry|action|actions))$/);
    if (!m) {
      return jsonResp({ ok: false, error: 'Invalid route' }, 404);
    }

    const deviceId = m[1];
    const subpath = m[2];
    const id = env.DECK_HUB.idFromName(deviceId);
    const stub = env.DECK_HUB.get(id);

    const fwdUrl = new URL(req.url);
    fwdUrl.pathname = subpath;
    return stub.fetch(new Request(fwdUrl.toString(), req));
  },
};

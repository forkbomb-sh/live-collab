// GD Live Collab relay.
// One Durable Object per room code. It just passes messages between the host
// and the friends in that room. It never looks inside them and stores nothing.

const POLL_WAIT_MS = 20000; // how long a poll waits for news before answering "nothing yet"
const DEAD_AFTER_MS = 45000; // nobody polled for this long = they left
const MAX_ENDPOINTS = 9; // host + 8 friends
const MAX_INBOX = 20000;

export default {
  async fetch(request, env) {
    const url = new URL(request.url);
    if (url.pathname === "/") {
      return new Response("GD Live Collab relay is running.\n");
    }
    const m = url.pathname.match(/^\/r\/([A-Za-z0-9]{4,12})\/(create|join|send|poll|leave)$/);
    if (!m) return new Response("not found", { status: 404 });
    const code = m[1].toUpperCase();
    return env.ROOMS.get(env.ROOMS.idFromName(code)).fetch(request);
  },
};

function json(obj, status = 200) {
  return new Response(JSON.stringify(obj), {
    status,
    headers: { "content-type": "application/json" },
  });
}

function randomToken() {
  const a = new Uint8Array(12);
  crypto.getRandomValues(a);
  return [...a].map((b) => b.toString(16).padStart(2, "0")).join("");
}

export class Room {
  constructor(state, env) {
    this.eps = new Map(); // id -> endpoint
    this.nextId = 1;
    this.hostAlive = false;
  }

  newEndpoint(id, name) {
    const ep = { id, name, token: randomToken(), inbox: [], seq: 0, last: Date.now(), waiter: null, closed: false };
    this.eps.set(id, ep);
    return ep;
  }

  wake(ep) {
    if (ep.waiter) {
      clearTimeout(ep.waiter.timer);
      ep.waiter.res();
      ep.waiter = null;
    }
  }

  push(ep, from, kind, data) {
    ep.inbox.push({ s: ++ep.seq, f: from, k: kind, d: data });
    if (ep.inbox.length > MAX_INBOX) {
      this.dropEndpoint(ep.id);
      return;
    }
    this.wake(ep);
  }

  closeRoom() {
    this.hostAlive = false;
    for (const ep of this.eps.values()) {
      ep.closed = true;
      this.wake(ep);
    }
  }

  dropEndpoint(id) {
    const ep = this.eps.get(id);
    if (!ep) return;
    this.eps.delete(id);
    ep.closed = true;
    this.wake(ep);
    if (id === 0) {
      this.closeRoom();
    } else {
      const host = this.eps.get(0);
      if (host) this.push(host, id, "leave", "");
    }
  }

  sweep() {
    const now = Date.now();
    for (const ep of [...this.eps.values()]) {
      if (!ep.waiter && now - ep.last > DEAD_AFTER_MS) this.dropEndpoint(ep.id);
    }
  }

  auth(url) {
    const id = Number(url.searchParams.get("id"));
    const ep = this.eps.get(id);
    if (!ep || ep.token !== url.searchParams.get("t")) return null;
    return ep;
  }

  async fetch(request) {
    const url = new URL(request.url);
    const action = url.pathname.split("/").pop();
    this.sweep();

    if (action === "create") {
      if (this.hostAlive) return json({ error: "code in use" }, 409);
      this.eps.clear();
      this.nextId = 1;
      const host = this.newEndpoint(0, (url.searchParams.get("name") || "Host").slice(0, 40));
      this.hostAlive = true;
      return json({ id: 0, token: host.token });
    }

    if (action === "join") {
      if (!this.hostAlive) return json({ error: "no such room" }, 404);
      if (this.eps.size >= MAX_ENDPOINTS) return json({ error: "room full" }, 403);
      const id = this.nextId++;
      const name = (url.searchParams.get("name") || "Player").slice(0, 40);
      const ep = this.newEndpoint(id, name);
      this.push(this.eps.get(0), id, "join", name);
      return json({ id, token: ep.token, hostName: this.eps.get(0).name });
    }

    const ep = this.auth(url);
    if (!ep) return json({ error: "gone" }, 410);

    if (action === "send") {
      ep.last = Date.now();
      let batch;
      try {
        batch = await request.json();
      } catch (e) {
        return json({ error: "bad json" }, 400);
      }
      if (!Array.isArray(batch)) return json({ error: "bad batch" }, 400);
      for (const m of batch) {
        if (typeof m.d !== "string") continue;
        if (ep.id !== 0) {
          // friends can only talk to the host
          const host = this.eps.get(0);
          if (host) this.push(host, ep.id, "m", m.d);
        } else if (m.to === "*") {
          for (const other of [...this.eps.values()]) {
            if (other.id !== 0 && other.id !== m.x) this.push(other, 0, "m", m.d);
          }
        } else {
          const other = this.eps.get(Number(m.to));
          if (other && other.id !== 0) this.push(other, 0, "m", m.d);
        }
      }
      return json({ ok: true });
    }

    if (action === "poll") {
      const after = Number(url.searchParams.get("after") || 0);
      ep.inbox = ep.inbox.filter((m) => m.s > after);
      ep.last = Date.now();
      if (ep.inbox.length === 0 && !ep.closed) {
        this.wake(ep); // a newer poll replaces an older one
        await new Promise((res) => {
          const timer = setTimeout(() => {
            ep.waiter = null;
            res();
          }, POLL_WAIT_MS);
          ep.waiter = { res, timer };
        });
        ep.last = Date.now();
      }
      return json({ msgs: ep.inbox, closed: ep.closed });
    }

    if (action === "leave") {
      this.dropEndpoint(ep.id);
      return json({ ok: true });
    }

    return json({ error: "unknown" }, 404);
  }
}

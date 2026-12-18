// radio-tool server (Deno): serves the HTML editor, reads/writes radios.json in the game's data
// folder, and proxies a few bilibili APIs (with the cookies.txt SESSDATA) so the page can list
// favorites. Start with radio-tool.cmd, or:
//   deno run --allow-net --allow-read --allow-write server.js
// Environment: GTA6_RADIO_DIR (data folder, default this machine's), GTA6_RADIO_PORT (8787).

const DATA = Deno.env.get("GTA6_RADIO_DIR") || "D:\\game\\shinen-amd\\bin\\plugins\\gta6-custom-radio";
const PORT = Number(Deno.env.get("GTA6_RADIO_PORT") || 8787);
const JSON_PATH = DATA + "\\radios.json";
const YT_TXT = DATA + "\\youtube.txt";
const COOKIE_TXT = DATA + "\\cookies.txt";

// ---- helpers -------------------------------------------------------------------------------
function cookie(name) {
  try {
    const txt = Deno.readTextFileSync(COOKIE_TXT);
    for (const line of txt.split(/\r?\n/)) {
      const p = line.split("\t");
      if (p.length >= 7 && p[5] === name) return p[6];
    }
  } catch {}
  return "";
}

function readRadios() {
  try {
    const obj = JSON.parse(Deno.readTextFileSync(JSON_PATH));
    // v2: the top-level "station" is the single wheel slot's name. Old v1 files lack it:
    // default to the first playlist's name, else "bilibili".
    if (!obj.station) obj.station = (obj.radios && obj.radios[0] && obj.radios[0].name) || "bilibili";
    return obj;
  } catch {
    // Missing or broken: fall back to the current youtube.txt as one default playlist.
    const radios = { version: 1, station: "bilibili", radios: [] };
    try {
      const def = { id: "default", name: "bilibili", shuffle: true, allow_long: false, sources: [] };
      for (const line of Deno.readTextFileSync(YT_TXT).split(/\r?\n/)) {
        const s = line.trim();
        if (!s || s.startsWith("#")) continue;
        const eq = s.indexOf("=");
        def.sources.push(eq >= 0 ? { name: s.slice(0, eq).trim(), url: s.slice(eq + 1).trim() } : { url: s });
      }
      radios.radios.push(def);
    } catch {}
    return radios;
  }
}

// ---- bilibili proxy ------------------------------------------------------------------------
const UA = "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/120 Safari/537.36";
const sess = cookie("SESSDATA");
const biliHeaders = {
  "Referer": "https://www.bilibili.com",
  "User-Agent": UA,
  ...(sess ? { "Cookie": "SESSDATA=" + sess } : {}),
};

// Full bilibili cookie header (every bilibili-domain cookie from cookies.txt): the nav /
// folder-list APIs need the whole session, not just SESSDATA.
function biliCookieHeader() {
  try {
    const parts = [];
    for (const line of Deno.readTextFileSync(COOKIE_TXT).split(/\r?\n/)) {
      const p = line.split("\t");
      if (p.length >= 7 && p[0].includes("bilibili")) parts.push(p[5] + "=" + p[6]);
    }
    return parts.length ? parts.join("; ") : "";
  } catch { return ""; }
}
const biliHeadersFull = () => {
  const c = biliCookieHeader();
  return {
    "Referer": "https://www.bilibili.com",
    "User-Agent": UA,
    ...(c ? { "Cookie": c } : {}),
  };
};

async function biliNav() {
  const r = await fetch("https://api.bilibili.com/x/web-interface/nav", { headers: biliHeadersFull() });
  const j = await r.json();
  if (j.code !== 0 || !j.data || !j.data.mid) throw new Error("not-logged-in");
  return { mid: j.data.mid, uname: j.data.uname || "" };
}

// List the logged-in user's own favorites folders (name + id + count), so the tool never
// asks for a raw media_id.
async function biliFolders() {
  const nav = await biliNav();
  const r = await fetch(`https://api.bilibili.com/x/v3/fav/folder/created/list-all?up_mid=${nav.mid}`, { headers: biliHeadersFull() });
  const j = await r.json();
  if (j.code !== 0) throw new Error("bili folders: " + j.message);
  return (j.data.list || []).map((f) => ({ id: f.id, title: f.title, count: f.media_count || 0 }));
}

async function biliView(bvid) {
  const r = await fetch(`https://api.bilibili.com/x/web-interface/view?bvid=${encodeURIComponent(bvid)}`, { headers: biliHeaders });
  const j = await r.json();
  if (j.code !== 0) throw new Error("bili view: " + j.message);
  const d = j.data;
  return { bvid: d.bvid, title: d.title, duration: d.duration, pic: d.pic, owner: d.owner.name };
}

async function biliFav(mediaId) {
  const r = await fetch(`https://api.bilibili.com/x/v3/fav/resource/list?media_id=${encodeURIComponent(mediaId)}&pn=1&ps=30&platform=web`, { headers: biliHeaders });
  const j = await r.json();
  if (j.code !== 0) throw new Error("bili fav: " + j.message);
  return (j.data.medias || []).map((m) => ({ bvid: m.bvid, title: m.title, duration: m.duration, pic: m.cover }));
}

// Collect every video of a bilibili folder (medialist / favlist) by paging through the API.
async function biliFavAll(mediaId) {
  const out = [];
  for (let pn = 1; pn <= 30; ++pn) {
    const r = await fetch(`https://api.bilibili.com/x/v3/fav/resource/list?media_id=${encodeURIComponent(mediaId)}&pn=${pn}&ps=20&platform=web`, { headers: biliHeaders });
    const j = await r.json();
    if (j.code !== 0) throw new Error("bili fav: " + j.message);
    const med = j.data.medias || [];
    for (const m of med) out.push({ id: m.bvid, title: m.title, duration: m.duration, pic: m.cover, type: "bilibili" });
    if (med.length < 20) break;
  }
  return out;
}

function parseBiliId(url) {
  let m = url.match(/medialist\/detail\/ml(\d+)/);
  if (m) return { type: "fav", id: m[1] };
  m = url.match(/favlist[?/]fid=(\d+)/);
  if (m) return { type: "fav", id: m[1] };
  m = url.match(/video\/(BV[0-9A-Za-z]+)/);
  if (m) return { type: "view", id: m[1] };
  return null;
}

// Expand a source into its songs: bilibili via the API, everything else via yt-dlp --flat-playlist.
async function sourceSongs(url) {
  const b = parseBiliId(url);
  if (b && b.type === "fav") return await biliFavAll(b.id);
  if (b && b.type === "view") {
    const v = await biliView(b.id);
    return [{ id: v.bvid, title: v.title, duration: v.duration, pic: v.pic, type: "bilibili" }];
  }
  const dlp = DATA + "\\tools\\yt-dlp.exe";
  const cmd = new Deno.Command(dlp, {
    args: ["--flat-playlist", "--dump-json", "--no-warnings", "--skip-download", "--cookies", COOKIE_TXT, url],
    stdout: "piped", stderr: "piped",
  });
  const { stdout, code } = await cmd.output();
  if (code !== 0) throw new Error("yt-dlp failed to list " + url);
  const out = [];
  for (const line of new TextDecoder().decode(stdout).split(/\r?\n/)) {
    if (!line.trim()) continue;
    try { const j = JSON.parse(line); out.push({ id: j.id, title: j.title, duration: j.duration || 0, type: "yt" }); } catch {}
  }
  return out;
}

// ---- HTTP server ---------------------------------------------------------------------------
async function handler(req) {
  const url = new URL(req.url);
  const send = (code, body, type = "application/json; charset=utf-8") =>
    new Response(body, { status: code, headers: { "content-type": type, "cache-control": "no-store", "access-control-allow-origin": "*" } });

  if (req.method === "OPTIONS") return send(204, "");

  if (url.pathname === "/" || url.pathname === "/index.html") {
    const html = await Deno.readTextFile(new URL("./index.html", import.meta.url));
    return send(200, html, "text/html; charset=utf-8");
  }
  // Tiny inline tab icon, so the browser stops asking for /favicon.ico.
  if (url.pathname === "/favicon.ico" || url.pathname === "/favicon.svg") {
    const svg = '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24"><defs><linearGradient id="g" x1="0" y1="0" x2="1" y2="1"><stop offset="0" stop-color="#0a84ff"/><stop offset=".55" stop-color="#5e5ce6"/><stop offset="1" stop-color="#bf5af2"/></linearGradient></defs><rect width="24" height="24" rx="6" fill="url(#g)"/><g fill="none" stroke="#fff" stroke-width="1.8" stroke-linecap="round"><path d="M6 10h12v7.5A1.5 1.5 0 0 1 16.5 19h-9A1.5 1.5 0 0 1 6 17.5z"/><path d="M9.5 19 17.5 6"/><circle cx="9.6" cy="14.4" r="2"/></g></svg>';
    return send(200, svg, "image/svg+xml");
  }
  // Read-only environment probe for the UI status pill (never touches any file).
  if (url.pathname === "/api/info") {
    const has = (p) => { try { Deno.statSync(p); return true; } catch { return false; } };
    let writable = true;
    try { const s = Deno.statSync(JSON_PATH); writable = !s.readonly; } catch { writable = true; }
    return send(200, JSON.stringify({
      data: DATA,
      json: JSON_PATH,
      cookies: has(COOKIE_TXT),
      radios: has(JSON_PATH),
      writable,
      ytDlp: has(DATA + "\\tools\\yt-dlp.exe"),
      version: 2,
    }));
  }
  if (url.pathname === "/api/radios" && req.method === "GET") return send(200, JSON.stringify(readRadios()));
  if (url.pathname === "/api/radios" && req.method === "POST") {
    const body = await req.text();
    let saved;
    try { saved = JSON.parse(body); } catch { return send(400, JSON.stringify({ error: "bad JSON" })); }
    await Deno.writeTextFile(JSON_PATH, body);
    // CN: the whole radios.json is replaced here, so drop any cover_* file no radio references.
    // Uploading a new cover for a radio replaces the old one on save; without this sweep the
    // replaced covers would pile up forever.
    try {
      const used = new Set();
      for (const r of saved.radios || []) {
        if (typeof r?.cover === "string" && /^cover_\d+\.(png|jpe?g|webp)$/i.test(r.cover)) used.add(r.cover);
        for (const s of r.sources || []) if (typeof s?.cover === "string") used.add(s.cover);
      }
      for (const entry of Deno.readDirSync(DATA)) {
        if (entry.isFile && /^cover_\d+\.(png|jpe?g|webp)$/i.test(entry.name) && !used.has(entry.name))
          try { Deno.removeSync(DATA + "\\" + entry.name); } catch {}
      }
    } catch {}
    return send(200, JSON.stringify({ ok: true }));
  }
  if (url.pathname === "/api/sources") {
    // The existing youtube.txt sources, so they can be dragged into a radio.
    const srcs = [];
    try {
      for (const line of Deno.readTextFileSync(YT_TXT).split(/\r?\n/)) {
        const s = line.trim();
        if (!s || s.startsWith("#")) continue;
        const eq = s.indexOf("=");
        srcs.push(eq >= 0 ? { name: s.slice(0, eq).trim(), url: s.slice(eq + 1).trim() } : { url: s });
      }
    } catch {}
    return send(200, JSON.stringify(srcs));
  }
  if (url.pathname === "/api/cover" && req.method === "POST") {
    // Saves an uploaded cover into the data folder; returns the file name for radios.json.
    const j = await req.json().catch(() => null);
    if (!j || typeof j.data !== "string") return send(400, JSON.stringify({ error: "no image data" }));
    const bin = Uint8Array.from(atob(j.data.split(",").pop() || ""), (c) => c.charCodeAt(0));
    const ext = (j.ext || "png").replace(/[^a-z0-9]/gi, "").toLowerCase() || "png";
    const name = "cover_" + Date.now() + "." + ext;
    await Deno.writeFile(DATA + "\\" + name, bin);
    return send(200, JSON.stringify({ file: name }));
  }
  if (url.pathname.startsWith("/api/cover/")) {
    const file = decodeURIComponent(url.pathname.slice("/api/cover/".length));
    if (file.includes("..") || file.includes("/") || file.includes("\\")) return send(400, "bad name", "text/plain");
    try {
      const data = await Deno.readFile(DATA + "\\" + file);
      const ext = (file.split(".").pop() || "").toLowerCase();
      const type = ext === "png" ? "image/png" : ext === "jpg" || ext === "jpeg" ? "image/jpeg" : ext === "webp" ? "image/webp" : "application/octet-stream";
      return new Response(data, { headers: { "content-type": type, "cache-control": "no-store", "access-control-allow-origin": "*" } });
    } catch { return send(404, "not found", "text/plain"); }
  }
  // Cover thumbnails proxied for the browser: i0/i1/i2.hdslb.com refuses cross-site <img> loads
  // (hotlink protection / tracker blocking), so the page asks us instead. Read-only, host-pinned
  // to bilibili's own CDN, https only on the way out.
  if (url.pathname === "/api/img") {
    let target = null;
    try { target = new URL(url.searchParams.get("url") || ""); } catch {}
    const okHost = target && (/(^|\.)hdslb\.com$/i.test(target.hostname) || /(^|\.)bilibili\.com$/i.test(target.hostname));
    if (!target || !okHost || (target.protocol !== "https:" && target.protocol !== "http:"))
      return send(400, JSON.stringify({ error: "url not allowed" }));
    target.protocol = "https:";
    try {
      const r = await fetch(target, { headers: { "Referer": "https://www.bilibili.com", "User-Agent": UA } });
      if (!r.ok) return send(502, JSON.stringify({ error: "upstream " + r.status }));
      const buf = new Uint8Array(await r.arrayBuffer());
      const type = (r.headers.get("content-type") || "image/jpeg").split(";")[0];
      return new Response(buf, { headers: { "content-type": type, "cache-control": "public, max-age=86400", "access-control-allow-origin": "*" } });
    } catch (e) { return send(502, JSON.stringify({ error: String(e.message || e) })); }
  }
  if (url.pathname === "/api/bili/view") {
    try { return send(200, JSON.stringify(await biliView(url.searchParams.get("bvid") || ""))); }
    catch (e) { return send(502, JSON.stringify({ error: String(e.message || e) })); }
  }
  if (url.pathname === "/api/bili/fav") {
    try { return send(200, JSON.stringify(await biliFav(url.searchParams.get("media_id") || ""))); }
    catch (e) { return send(502, JSON.stringify({ error: String(e.message || e) })); }
  }
  if (url.pathname === "/api/bili/folders") {
    try { return send(200, JSON.stringify(await biliFolders())); }
    catch (e) {
      const msg = String(e.message || e);
      return send(msg.includes("not-logged-in") ? 401 : 502, JSON.stringify({ error: msg.includes("not-logged-in") ? "not-logged-in" : msg }));
    }
  }
  if (url.pathname === "/api/source/songs") {
    try { return send(200, JSON.stringify(await sourceSongs(url.searchParams.get("url") || ""))); }
    catch (e) { return send(502, JSON.stringify({ error: String(e.message || e) })); }
  }
  return send(404, JSON.stringify({ error: "not found" }));
}

console.log(`radio-tool: http://127.0.0.1:${PORT}  (data: ${DATA})`);
Deno.serve({ port: PORT, hostname: "127.0.0.1" }, handler);

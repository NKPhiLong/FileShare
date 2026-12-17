/**
 * Gọi cầu nối gateway.py (/api). Cầu nối nói giao thức FileShare/1.0 với fs_server
 * trên đúng một kết nối TCP cho mỗi phiên đăng nhập.
 */

/** Phản hồi RES của server: mã, thông điệp, các dòng dữ liệu (cột cách nhau bằng TAB). */
export interface Res { code: number; msg: string; lines: string[]; ms?: number; offset?: number; user?: string; server?: string }

export interface Transfer { kind: 'upload' | 'download'; group: string; path: string; size: number; offset: number; done: number; startedAt: number }
export interface Status { loggedIn: boolean; user: string | null; server: string | null; defaultServer: string; transfer: Transfer | null }

export class ApiError extends Error {
  constructor(public status: number, message: string, public lost = false, public busy = false) { super(message); }
}

/** Lỗi theo mã trạng thái của giao thức (4xx, 5xx): message là thông điệp server gửi về. */
export class ProtoError extends Error {
  constructor(public code: number, message: string) { super(message); }
}

let onLost: (msg: string) => void = () => {};
export const setOnLost = (fn: (msg: string) => void) => { onLost = fn; };

async function call<T>(url: string, body?: unknown): Promise<T> {
  let r: Response;
  try {
    r = await fetch(url, body === undefined ? undefined : {
      method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body),
    });
  } catch {
    throw new ApiError(0, 'Không kết nối được cầu nối gateway.py. Kiểm tra đã chạy "python3 gui/gateway.py".');
  }
  let data: { error?: string; lost?: boolean; busy?: boolean } | null = null;
  try { data = await r.json(); } catch { /* không phải JSON */ }
  if (!r.ok) {
    const msg = data?.error ?? `HTTP ${r.status}`;
    if (data?.lost) onLost(msg);
    throw new ApiError(r.status, msg, !!data?.lost, !!data?.busy);
  }
  return data as T;
}

/** Gửi một lệnh của giao thức qua cầu nối, trả về RES nguyên vẹn. */
export const cmd = (name: string, ...args: string[]) => call<Res>('/api/cmd', { cmd: name, args });

/** Như cmd nhưng mã ≥ 300 thì ném ProtoError với thông điệp của server. */
export async function must(name: string, ...args: string[]): Promise<Res> {
  const r = await cmd(name, ...args);
  if (r.code >= 300) throw new ProtoError(r.code, r.msg);
  return r;
}

export const api = {
  status: () => call<Status>('/api/status'),
  register: (server: string, user: string, pass: string) => call<Res>('/api/register', { server, user, pass }),
  login: (server: string, user: string, pass: string) => call<Res>('/api/login', { server, user, pass }),
  logout: () => call<Res>('/api/logout', {}),
  uploadStart: (group: string, path: string, size: number) => call<Res>('/api/upload/start', { group, path, size }),
  cancelTransfer: () => call<{ ok: boolean }>('/api/transfer/cancel', {}),
  downloadUrl: (group: string, path: string) => `/api/download?group=${encodeURIComponent(group)}&path=${encodeURIComponent(path)}`,
};

/* ------------------------------------------------------------------ đọc dữ liệu RES */
const cols = (r: Res) => r.lines.filter((l) => l.length).map((l) => l.split('\t'));

export type Role = 'leader' | 'member' | 'requested' | 'invited' | 'none';
export interface Group { name: string; leader: string; members: number; role: Role; created: number }
export interface Member { user: string; leader: boolean; joined: number; online: boolean }
export interface JoinRequest { user: string; time: number }
export interface Invite { group: string; by: string; time: number }
export interface Entry { dir: boolean; size: number; mtime: number; name: string }

export const parse = {
  groups: (r: Res): Group[] => cols(r).map(([name, leader, n, role, created]) => ({ name, leader, members: +n, role: role as Role, created: +created })),
  members: (r: Res): Member[] => cols(r).map(([user, role, joined, online]) => ({ user, leader: role === 'leader', joined: +joined, online: online === '1' })),
  requests: (r: Res): JoinRequest[] => cols(r).map(([user, time]) => ({ user, time: +time })),
  invites: (r: Res): Invite[] => cols(r).map(([group, by, time]) => ({ group, by, time: +time })),
  entries: (r: Res): Entry[] => cols(r).map(([k, size, mtime, name]) => ({ dir: k === 'D', size: +size, mtime: +mtime, name })),
  kv: (r: Res): Record<string, string> => Object.fromEntries(cols(r).map(([k, v]) => [k, v])),
};

/* ------------------------------------------------------------------ định dạng */
export function fmtSize(n: number): string {
  if (n < 1024) return `${n} B`;
  const u = ['KB', 'MB', 'GB', 'TB'];
  let v = n / 1024, i = 0;
  while (v >= 1024 && i < u.length - 1) { v /= 1024; i++; }
  return `${v.toLocaleString('vi-VN', { maximumFractionDigits: 1 })} ${u[i]}`;
}

export function fmtTime(epoch: number): string {
  if (!epoch) return '—';
  const d = new Date(epoch * 1000);
  const p = (x: number) => String(x).padStart(2, '0');
  return `${p(d.getDate())}/${p(d.getMonth() + 1)}/${d.getFullYear()} ${p(d.getHours())}:${p(d.getMinutes())}`;
}

/** Nối đường dẫn trong nhóm ('' là gốc). */
export const joinPath = (dir: string, name: string) => (dir ? `${dir}/${name}` : name);
export const errMsg = (e: unknown) => (e instanceof Error ? e.message : String(e));

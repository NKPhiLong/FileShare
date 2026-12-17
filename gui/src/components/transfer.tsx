import React, { createContext, useContext, useRef, useState } from 'react';
import { Upload, Download, Pause, Play, X, Square } from 'lucide-react';
import { api, ApiError, errMsg, fmtSize, type Res, type Transfer } from '../services/api';
import { Button, ProgressBar, useUi } from './ui';

/**
 * Upload hai bước qua cầu nối:
 *  1) /api/upload/start: lệnh UPLOAD, server trả 150 READY kèm offset (số byte đã có từ lần trước);
 *  2) /api/upload/data: gửi cả file, cầu nối băm phần [0, offset) và gửi phần còn lại thành các frame DATA, rồi END.
 * Tạm dừng = hủy yêu cầu HTTP: cầu nối gửi ABORT, server trả 499 và giữ file .part để tiếp tục.
 */
export interface UploadState {
  file: File; group: string; path: string;
  phase: 'starting' | 'sending' | 'paused' | 'done' | 'error';
  loaded: number; offset: number; msg: string; t0: number; speed: number;
}

interface Ctx { up: UploadState | null; start: (group: string, path: string, file: File) => void; pause: () => void; resume: () => void; dismiss: () => void; doneTick: number }
const UploadCtx = createContext<Ctx>({ up: null, start: () => {}, pause: () => {}, resume: () => {}, dismiss: () => {}, doneTick: 0 });
export const useUpload = () => useContext(UploadCtx);

export const UploadProvider: React.FC<{ children: React.ReactNode }> = ({ children }) => {
  const [up, setUp] = useState<UploadState | null>(null);
  const [doneTick, setDoneTick] = useState(0);
  const xhr = useRef<XMLHttpRequest | null>(null);
  const pausing = useRef(false);
  const patch = (p: Partial<UploadState>) => setUp((u) => (u ? { ...u, ...p } : u));

  const start = async (group: string, path: string, file: File) => {
    pausing.current = false;
    setUp({ file, group, path, phase: 'starting', loaded: 0, offset: 0, msg: 'Đang xin phép server (UPLOAD)…', t0: Date.now(), speed: 0 });
    let r: Res;
    try { r = await api.uploadStart(group, path, file.size); }
    catch (e) { patch({ phase: 'error', msg: errMsg(e) }); return; }
    if (r.code !== 150) { patch({ phase: 'error', msg: r.msg }); return; }
    const offset = r.offset ?? 0;
    const t0 = Date.now();
    patch({ phase: 'sending', offset, loaded: offset, t0,
      msg: offset > 0 ? `Server đã có ${fmtSize(offset)} từ lần trước, tiếp tục từ vị trí này` : 'Đang gửi dữ liệu' });
    const x = new XMLHttpRequest();
    xhr.current = x;
    x.open('POST', '/api/upload/data');
    x.setRequestHeader('Content-Type', 'application/octet-stream');
    x.upload.onprogress = (e) => {
      const sec = (Date.now() - t0) / 1000;
      patch({ loaded: Math.max(e.loaded, offset), speed: sec > 0.2 ? Math.max(0, e.loaded - offset) / sec : 0 });
    };
    const paused = () => patch({ phase: 'paused', msg: 'Đã tạm dừng. Server giữ phần đã nhận; bấm “Tiếp tục” để gửi tiếp từ chỗ dừng.' });
    x.onabort = paused;
    x.onerror = () => (pausing.current ? paused() : patch({ phase: 'error', msg: 'Mất kết nối tới cầu nối khi đang gửi' }));
    x.onload = () => {
      let res: Res | null = null;
      try { res = JSON.parse(x.responseText); } catch { /* không phải JSON */ }
      if (!res) { patch({ phase: 'error', msg: `HTTP ${x.status}` }); return; }
      if (x.status !== 200) { patch({ phase: 'error', msg: (res as unknown as { error: string }).error ?? `HTTP ${x.status}` }); return; }
      if (res.code === 200) { patch({ phase: 'done', loaded: file.size, msg: res.msg }); setDoneTick((t) => t + 1); }
      else if (res.code === 499) paused();
      else patch({ phase: 'error', msg: res.msg });
    };
    x.send(file);
  };

  const pause = () => { pausing.current = true; xhr.current?.abort(); api.cancelTransfer().catch(() => {}); };
  const resume = () => { if (up) start(up.group, up.path, up.file); };
  const dismiss = () => setUp(null);
  return <UploadCtx.Provider value={{ up, start, pause, resume, dismiss, doneTick }}>{children}</UploadCtx.Provider>;
};

/** Thẻ tiến độ truyền file ở góc màn hình: upload (từ trình duyệt) và download (tiến độ cầu nối báo). */
export const TransferPanel: React.FC<{ transfer: Transfer | null }> = ({ transfer }) => {
  const u = useUi();
  const { up, pause, resume, dismiss } = useUpload();
  const [cancelErr, setCancelErr] = useState<string | null>(null);
  const down = transfer?.kind === 'download' ? transfer : null;
  if (!up && !down) return null;
  const name = (p: string) => p.split('/').pop() || p;
  return (
    <div className="fixed bottom-4 right-4 z-50 w-[22rem] max-w-[calc(100vw-2rem)] space-y-2">
      {up && (
        <div className={`rounded-2xl p-4 ${u.card}`}>
          <div className="flex items-center gap-2">
            <span className={`w-8 h-8 rounded-lg flex items-center justify-center ${u.t.accentIconBg}`}><Upload className="w-4 h-4" /></span>
            <div className="min-w-0 flex-1">
              <div className={`text-xs font-bold truncate ${u.text}`}>{up.file.name}</div>
              <div className={`text-[11px] truncate ${u.muted}`}>Tải lên {up.group}:/{up.path}</div>
            </div>
            {(up.phase === 'done' || up.phase === 'error' || up.phase === 'paused') &&
              <button onClick={dismiss} title="Đóng" className={`p-1 rounded-lg cursor-pointer ${u.text2} ${u.hover}`}><X className="w-4 h-4" /></button>}
          </div>
          <ProgressBar className="mt-3" parts={[{ value: up.loaded, cls: up.phase === 'error' ? 'bg-rose-500' : up.phase === 'done' ? 'bg-emerald-500' : 'bg-[#C25E3E]' }, { value: Math.max(0, up.file.size - up.loaded), cls: '' }]} />
          <div className={`flex justify-between text-[11px] mt-1 font-mono ${u.text2}`}>
            <span>{fmtSize(up.loaded)} / {fmtSize(up.file.size)}</span>
            {up.phase === 'sending' && up.speed > 0 && <span>{fmtSize(up.speed)}/s</span>}
          </div>
          <div className={`text-[11px] mt-1 ${up.phase === 'error' ? 'text-rose-700' : up.phase === 'done' ? 'text-emerald-700' : u.text2}`}>{up.msg}</div>
          {up.phase === 'sending' && <Button className="mt-2" icon={<Pause className="w-3.5 h-3.5" />} onClick={pause}>Tạm dừng</Button>}
          {up.phase === 'paused' && <Button variant="primary" className="mt-2" icon={<Play className="w-3.5 h-3.5" />} onClick={resume}>Tiếp tục</Button>}
        </div>
      )}
      {down && (
        <div className={`rounded-2xl p-4 ${u.card}`}>
          <div className="flex items-center gap-2">
            <span className={`w-8 h-8 rounded-lg flex items-center justify-center ${u.t.accentIconBg}`}><Download className="w-4 h-4" /></span>
            <div className="min-w-0 flex-1">
              <div className={`text-xs font-bold truncate ${u.text}`}>{name(down.path)}</div>
              <div className={`text-[11px] truncate ${u.muted}`}>Tải xuống từ {down.group}{down.offset > 0 ? ` · tiếp tục từ ${fmtSize(down.offset)}` : ''}</div>
            </div>
          </div>
          <ProgressBar className="mt-3" parts={[{ value: down.done, cls: 'bg-[#C25E3E]' }, { value: Math.max(0, down.size - down.done), cls: '' }]} />
          <div className={`text-[11px] mt-1 font-mono ${u.text2}`}>{fmtSize(down.done)} / {fmtSize(down.size)}</div>
          <Button className="mt-2" icon={<Square className="w-3.5 h-3.5" />}
            onClick={() => api.cancelTransfer().then(() => setCancelErr(null)).catch((e) => setCancelErr(e instanceof ApiError ? e.message : errMsg(e)))}>Dừng</Button>
          <div className={`text-[11px] mt-1 ${u.muted}`}>Đã dừng thì dùng “Tiếp tục” trong danh sách tải xuống của trình duyệt để tải tiếp.</div>
          {cancelErr && <div className="text-[11px] mt-1 text-rose-700">{cancelErr}</div>}
        </div>
      )}
    </div>
  );
};

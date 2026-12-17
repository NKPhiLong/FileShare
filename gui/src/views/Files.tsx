import React, { useRef, useState } from 'react';
import { Folder, FileText, FolderPlus, Upload, RefreshCw, Download, Copy, Pencil, MoveRight, Trash2, ChevronRight } from 'lucide-react';
import { Button, Card, Dialog, Empty, Input, Loading, Notice, PageHeader, Pill, useApi, useUi } from '../components/ui';
import { GroupSelect, PickGroupCard, useMyGroups } from '../components/GroupPicker';
import { useUpload } from '../components/transfer';
import { api, errMsg, fmtSize, fmtTime, joinPath, must, parse, type Entry } from '../services/api';
import type { Tab } from '../App';

/** LIST, MKDIR, UPLOAD, DOWNLOAD, COPY; trưởng nhóm thêm RENAME, MOVE, DELETE. */
export const FilesView: React.FC<{ group: string | null; me: string; onPick: (g: string) => void; onTab: (t: Tab) => void; busy: boolean }> = ({ group, onPick, busy }) => {
  const mine = useMyGroups(group);
  const current = mine.data?.find((g) => g.name === group);
  if (!group || (mine.data && !current)) {
    return <><PageHeader title="Tệp và thư mục" /><PickGroupCard q={mine} onPick={onPick} stale={mine.data && group ? group : null} /></>;
  }
  return <Files key={group} group={group} leader={current?.role === 'leader'} groups={mine.data ?? []} onPick={onPick} busy={busy} />;
};

type Dlg = { kind: 'mkdir' } | { kind: 'rename' | 'delete' | 'copy' | 'move'; e: Entry } | null;

const Files: React.FC<{ group: string; leader: boolean; groups: NonNullable<ReturnType<typeof useMyGroups>['data']>; onPick: (g: string) => void; busy: boolean }> = ({ group, leader, groups, onPick, busy }) => {
  const u = useUi();
  const [path, setPath] = useState('');
  const { start, up, doneTick } = useUpload();
  const q = useApi(() => must('LIST', group, path).then(parse.entries), [group, path, doneTick]);
  const [msg, setMsg] = useState<{ tone: 'good' | 'error'; text: string } | null>(null);
  const [dlg, setDlg] = useState<Dlg>(null);
  const [text, setText] = useState('');
  const [dest, setDest] = useState('');
  const fileInput = useRef<HTMLInputElement>(null);
  const uploading = up?.phase === 'starting' || up?.phase === 'sending';
  const blocked = busy || uploading;

  const run = async (fn: () => Promise<{ msg: string }>) => {
    try { setMsg({ tone: 'good', text: (await fn()).msg }); setDlg(null); q.reload(); }
    catch (e) { setMsg({ tone: 'error', text: errMsg(e) }); setDlg(null); }
  };
  const open = (d: Dlg, initial = '') => { setDlg(d); setText(initial); setDest(path); setMsg(null); };
  const crumbs = path ? path.split('/') : [];
  const full = (e: Entry) => joinPath(path, e.name);

  const submit = (e: React.FormEvent) => {
    e.preventDefault();
    if (!dlg) return;
    if (dlg.kind === 'mkdir') run(() => must('MKDIR', group, joinPath(path, text.trim())));
    else if (dlg.kind === 'rename') run(() => must('RENAME', group, full(dlg.e), text.trim()));
    else if (dlg.kind === 'delete') run(() => must('DELETE', group, full(dlg.e)));
    else run(() => must(dlg.kind === 'copy' ? 'COPY' : 'MOVE', group, full(dlg.e), dest));
  };
  const onFile = (e: React.ChangeEvent<HTMLInputElement>) => {
    const f = e.target.files?.[0];
    e.target.value = '';
    if (f) { setMsg(null); start(group, joinPath(path, f.name), f); }
  };
  const iconBtn = (title: string, icon: React.ReactNode, onClick: () => void, danger = false) => (
    <button title={title} aria-label={title} onClick={onClick} disabled={blocked}
      className={`p-1.5 rounded-lg cursor-pointer disabled:opacity-40 disabled:cursor-not-allowed ${danger ? 'text-rose-600 hover:bg-rose-50' : `${u.text2} ${u.hover}`}`}>{icon}</button>
  );

  return (
    <>
      <PageHeader title="Tệp và thư mục" badge={group}
        actions={<>
          <GroupSelect groups={groups} value={group} onPick={onPick} />
          <Button icon={<RefreshCw className="w-4 h-4" />} onClick={() => q.reload()}>Làm mới</Button>
          <Button icon={<FolderPlus className="w-4 h-4" />} disabled={blocked} onClick={() => open({ kind: 'mkdir' })}>Tạo thư mục</Button>
          <Button variant="primary" icon={<Upload className="w-4 h-4" />} disabled={blocked} onClick={() => fileInput.current?.click()}>Tải file lên</Button>
          <input ref={fileInput} type="file" className="hidden" onChange={onFile} />
        </>} />
      {msg && <Notice tone={msg.tone} className="mb-4">{msg.text}</Notice>}
      {busy && <Notice tone="warn" className="mb-4">Kết nối đang truyền file; các thao tác khác chờ tới khi truyền xong.</Notice>}

      <Card pad={false}>
        <div className={`flex flex-wrap items-center gap-1 px-5 py-3 border-b text-xs ${u.softBorder}`}>
          <button onClick={() => setPath('')} className={`font-bold cursor-pointer hover:underline ${crumbs.length ? u.text2 : u.accent}`}>{group}</button>
          {crumbs.map((c, i) => (
            <React.Fragment key={i}>
              <ChevronRight className={`w-3.5 h-3.5 ${u.muted}`} />
              <button onClick={() => setPath(crumbs.slice(0, i + 1).join('/'))} className={`font-bold cursor-pointer hover:underline ${i === crumbs.length - 1 ? u.accent : u.text2}`}>{c}</button>
            </React.Fragment>
          ))}
          <span className="ml-auto"><Pill tone={leader ? 'accent' : 'good'}>{leader ? 'Trưởng nhóm' : 'Thành viên: không đổi tên, xóa, di chuyển'}</Pill></span>
        </div>
        {q.error && <div className="p-5"><Notice tone="error"><b>Lỗi:</b> {q.error}</Notice></div>}
        {!q.data ? (q.error ? null : <Loading />) : !q.data.length ? <div className="p-5"><Empty>Thư mục trống.</Empty></div> : (
          <div className="overflow-x-auto">
            <table className="w-full text-sm">
              <thead><tr className={`text-left text-[11px] uppercase tracking-wide ${u.muted}`}>
                <th className="px-5 py-3 font-semibold">Tên</th><th className="px-3 py-3 font-semibold text-right">Kích thước</th>
                <th className="px-3 py-3 font-semibold">Sửa đổi</th><th className="px-5 py-3" />
              </tr></thead>
              <tbody>{q.data.map((e) => (
                <tr key={e.name} className={`border-t ${u.softBorder}`}>
                  <td className="px-5 py-2.5">
                    {e.dir
                      ? <button onClick={() => setPath(full(e))} className={`flex items-center gap-2 font-semibold cursor-pointer hover:underline ${u.text}`}><Folder className="w-4 h-4 text-[#C25E3E]" />{e.name}</button>
                      : <span className={`flex items-center gap-2 ${u.text}`}><FileText className={`w-4 h-4 ${u.muted}`} />{e.name}</span>}
                  </td>
                  <td className={`px-3 py-2.5 text-right font-mono whitespace-nowrap ${u.text2}`}>{e.dir ? '—' : fmtSize(e.size)}</td>
                  <td className={`px-3 py-2.5 whitespace-nowrap ${u.text2}`}>{fmtTime(e.mtime)}</td>
                  <td className="px-5 py-2.5">
                    <div className="flex justify-end gap-0.5">
                      {!e.dir && (blocked
                        ? iconBtn('Tải xuống', <Download className="w-4 h-4" />, () => {})
                        : <a href={api.downloadUrl(group, full(e))} download={e.name} title="Tải xuống" aria-label="Tải xuống"
                            className={`p-1.5 rounded-lg ${u.text2} ${u.hover}`}><Download className="w-4 h-4" /></a>)}
                      {iconBtn('Sao chép', <Copy className="w-4 h-4" />, () => open({ kind: 'copy', e }))}
                      {leader && iconBtn('Đổi tên', <Pencil className="w-4 h-4" />, () => open({ kind: 'rename', e }, e.name))}
                      {leader && iconBtn('Di chuyển', <MoveRight className="w-4 h-4" />, () => open({ kind: 'move', e }))}
                      {leader && iconBtn('Xóa', <Trash2 className="w-4 h-4" />, () => open({ kind: 'delete', e }), true)}
                    </div>
                  </td>
                </tr>
              ))}</tbody>
            </table>
          </div>
        )}
      </Card>

      <Dialog open={!!dlg} onClose={() => setDlg(null)}
        title={!dlg ? '' : { mkdir: 'Tạo thư mục', rename: 'Đổi tên', delete: 'Xóa', copy: 'Sao chép', move: 'Di chuyển' }[dlg.kind]}>
        {dlg && (
          <form onSubmit={submit} className="space-y-3">
            {dlg.kind === 'mkdir' && <Input label={`Tên thư mục mới trong /${path}`} value={text} onChange={(e) => setText(e.target.value)} autoFocus required />}
            {dlg.kind === 'rename' && <Input label={`Tên mới cho “${dlg.e.name}”`} value={text} onChange={(e) => setText(e.target.value)} onFocus={(e) => e.target.select()} autoFocus required />}
            {dlg.kind === 'delete' && <div className={`text-sm ${u.text}`}>Xóa vĩnh viễn {dlg.e.dir ? 'thư mục' : 'file'} <b>/{full(dlg.e)}</b>{dlg.e.dir ? ' và toàn bộ nội dung bên trong' : ''}? Không hoàn tác được.</div>}
            {(dlg.kind === 'copy' || dlg.kind === 'move') && <>
              <div className={`text-sm ${u.text}`}>{dlg.kind === 'copy' ? 'Sao chép' : 'Di chuyển'} <b>/{full(dlg.e)}</b> vào thư mục:</div>
              <FolderPicker group={group} value={dest} onChange={setDest} />
            </>}
            <div className="flex justify-end gap-2">
              <Button type="button" onClick={() => setDlg(null)}>Hủy</Button>
              <Button type="submit" variant={dlg.kind === 'delete' ? 'danger' : 'primary'}>
                {{ mkdir: 'Tạo thư mục', rename: 'Đổi tên', delete: 'Xóa', copy: 'Sao chép vào đây', move: 'Di chuyển vào đây' }[dlg.kind]}
              </Button>
            </div>
          </form>
        )}
      </Dialog>
    </>
  );
};

/** Chọn thư mục đích cho COPY / MOVE: duyệt cây thư mục của nhóm bằng LIST. */
const FolderPicker: React.FC<{ group: string; value: string; onChange: (p: string) => void }> = ({ group, value, onChange }) => {
  const u = useUi();
  const q = useApi(() => must('LIST', group, value).then((r) => parse.entries(r).filter((e) => e.dir)), [group, value]);
  const crumbs = value ? value.split('/') : [];
  return (
    <div className={`rounded-xl border ${u.softBorder} bg-white`}>
      <div className={`flex flex-wrap items-center gap-1 px-3 py-2 border-b text-xs ${u.softBorder}`}>
        <button type="button" onClick={() => onChange('')} className={`font-bold cursor-pointer hover:underline ${u.accent}`}>/ (gốc nhóm)</button>
        {crumbs.map((c, i) => (
          <React.Fragment key={i}><ChevronRight className={`w-3 h-3 ${u.muted}`} />
            <button type="button" onClick={() => onChange(crumbs.slice(0, i + 1).join('/'))} className={`font-bold cursor-pointer hover:underline ${u.text2}`}>{c}</button></React.Fragment>
        ))}
      </div>
      <div className="max-h-48 overflow-y-auto p-1">
        {q.error && <div className="p-2 text-xs text-rose-700">{q.error}</div>}
        {q.data && !q.data.length && <div className={`p-2 text-xs ${u.muted}`}>Không có thư mục con.</div>}
        {q.data?.map((e) => (
          <button type="button" key={e.name} onClick={() => onChange(joinPath(value, e.name))}
            className={`w-full flex items-center gap-2 px-2 py-1.5 rounded-lg text-xs text-left cursor-pointer ${u.text} ${u.hover}`}>
            <Folder className="w-3.5 h-3.5 text-[#C25E3E]" />{e.name}
          </button>
        ))}
      </div>
    </div>
  );
};

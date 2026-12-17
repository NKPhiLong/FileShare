import React, { useState } from 'react';
import { Plus, FolderOpen, UserRound, LogIn, Mail } from 'lucide-react';
import { Button, Card, Dialog, Empty, Input, Notice, PageHeader, Pill, Loading, useApi, useUi } from '../components/ui';
import { errMsg, fmtTime, must, parse, type Role } from '../services/api';
import type { Tab } from '../App';

export const ROLE: Record<Role, { label: string; tone: 'accent' | 'good' | 'warn' | 'info' | 'neutral' }> = {
  leader: { label: 'Trưởng nhóm', tone: 'accent' },
  member: { label: 'Thành viên', tone: 'good' },
  requested: { label: 'Đã xin vào, chờ duyệt', tone: 'warn' },
  invited: { label: 'Được mời', tone: 'info' },
  none: { label: 'Chưa tham gia', tone: 'neutral' },
};

/** GROUP_LIST, GROUP_CREATE, JOIN_REQUEST. */
export const GroupsView: React.FC<{ onOpen: (g: string, t: Tab) => void; onTab: (t: Tab) => void; flash?: string | null; onFlashShown?: () => void }> = ({ onOpen, onTab, flash, onFlashShown }) => {
  const u = useUi();
  const q = useApi(() => must('GROUP_LIST').then(parse.groups), [], 10000);
  const [msg, setMsg] = useState<{ tone: 'good' | 'error'; text: string } | null>(flash ? { tone: 'good', text: flash } : null);
  React.useEffect(() => { if (flash) onFlashShown?.(); }, []);   // eslint-disable-line react-hooks/exhaustive-deps
  const [creating, setCreating] = useState(false);
  const [name, setName] = useState('');

  const run = async (fn: () => Promise<{ msg: string }>) => {
    try { setMsg({ tone: 'good', text: (await fn()).msg }); q.reload(); return true; }
    catch (e) { setMsg({ tone: 'error', text: errMsg(e) }); return false; }
  };
  const create = async (e: React.FormEvent) => {
    e.preventDefault();
    if (await run(() => must('GROUP_CREATE', name.trim()))) { setCreating(false); setName(''); }
  };

  return (
    <>
      <PageHeader title="Danh sách nhóm" desc="Tất cả nhóm trên server và vai trò của bạn trong từng nhóm."
        actions={<Button variant="primary" icon={<Plus className="w-4 h-4" />} onClick={() => { setCreating(true); setMsg(null); }}>Tạo nhóm</Button>} />
      {msg && <Notice tone={msg.tone} className="mb-4">{msg.text}</Notice>}
      {q.error && <Notice tone="error" className="mb-4"><b>Lỗi:</b> {q.error}</Notice>}
      <Card pad={false}>
        {!q.data ? (q.error ? null : <Loading />) : !q.data.length ? <div className="p-5"><Empty>Chưa có nhóm nào. Bấm “Tạo nhóm” để bắt đầu.</Empty></div> : (
          <div className="overflow-x-auto">
            <table className="w-full text-sm">
              <thead><tr className={`text-left text-[11px] uppercase tracking-wide ${u.muted}`}>
                <th className="px-5 py-3 font-semibold">Nhóm</th><th className="px-3 py-3 font-semibold">Trưởng nhóm</th>
                <th className="px-3 py-3 font-semibold text-right">Thành viên</th><th className="px-3 py-3 font-semibold">Ngày tạo</th>
                <th className="px-3 py-3 font-semibold">Vai trò của bạn</th><th className="px-5 py-3" />
              </tr></thead>
              <tbody>{q.data.map((g) => (
                <tr key={g.name} className={`border-t ${u.softBorder}`}>
                  <td className={`px-5 py-3 font-bold ${u.text}`}>{g.name}</td>
                  <td className={`px-3 py-3 ${u.text2}`}>{g.leader}</td>
                  <td className={`px-3 py-3 text-right font-mono ${u.text2}`}>{g.members}</td>
                  <td className={`px-3 py-3 whitespace-nowrap ${u.text2}`}>{fmtTime(g.created)}</td>
                  <td className="px-3 py-3"><Pill tone={ROLE[g.role].tone}>{ROLE[g.role].label}</Pill></td>
                  <td className="px-5 py-3">
                    <div className="flex justify-end gap-2">
                      {(g.role === 'leader' || g.role === 'member') && <>
                        <Button icon={<FolderOpen className="w-3.5 h-3.5" />} onClick={() => onOpen(g.name, 'files')}>Tệp</Button>
                        <Button icon={<UserRound className="w-3.5 h-3.5" />} onClick={() => onOpen(g.name, 'members')}>Thành viên</Button>
                      </>}
                      {g.role === 'none' && <Button icon={<LogIn className="w-3.5 h-3.5" />} onClick={() => run(() => must('JOIN_REQUEST', g.name))}>Xin vào nhóm</Button>}
                      {g.role === 'invited' && <Button icon={<Mail className="w-3.5 h-3.5" />} onClick={() => onTab('invites')}>Xem lời mời</Button>}
                    </div>
                  </td>
                </tr>
              ))}</tbody>
            </table>
          </div>
        )}
      </Card>
      <Dialog open={creating} onClose={() => setCreating(false)} title="Tạo nhóm">
        <form onSubmit={create} className="space-y-3">
          <Input label="Tên nhóm" value={name} onChange={(e) => setName(e.target.value)} autoFocus required />
          <div className={`text-[11px] ${u.muted}`}>1–32 ký tự: chữ, số, dấu _ - . ; bạn sẽ là trưởng nhóm.</div>
          <div className="flex justify-end gap-2"><Button type="button" onClick={() => setCreating(false)}>Hủy</Button><Button type="submit" variant="primary">Tạo nhóm</Button></div>
        </form>
      </Dialog>
    </>
  );
};

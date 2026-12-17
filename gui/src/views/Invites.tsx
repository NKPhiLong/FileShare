import React, { useState } from 'react';
import { Check, X, FolderOpen } from 'lucide-react';
import { Button, Card, Empty, Loading, Notice, PageHeader, useApi, useUi } from '../components/ui';
import { errMsg, fmtTime, must, parse } from '../services/api';
import type { Tab } from '../App';

/** INVITE_LIST, INVITE_ACCEPT, INVITE_DECLINE. */
export const InvitesView: React.FC<{ onChanged: () => void; onOpen: (g: string, t: Tab) => void }> = ({ onChanged, onOpen }) => {
  const u = useUi();
  const q = useApi(() => must('INVITE_LIST').then(parse.invites), [], 10000);
  const [msg, setMsg] = useState<{ tone: 'good' | 'error'; text: string; group?: string } | null>(null);
  const decide = async (group: string, accept: boolean) => {
    try {
      const r = await must(accept ? 'INVITE_ACCEPT' : 'INVITE_DECLINE', group);
      setMsg({ tone: 'good', text: r.msg, group: accept ? group : undefined });
    } catch (e) { setMsg({ tone: 'error', text: errMsg(e) }); }
    q.reload(); onChanged();
  };
  return (
    <>
      <PageHeader title="Lời mời" desc="Lời mời vào nhóm do trưởng nhóm gửi tới bạn." />
      {msg && <Notice tone={msg.tone} className="mb-4 flex items-center justify-between gap-2">
        <span>{msg.text}</span>
        {msg.group && <Button className="!py-1" icon={<FolderOpen className="w-3.5 h-3.5" />} onClick={() => onOpen(msg.group!, 'files')}>Mở tệp của nhóm</Button>}
      </Notice>}
      {q.error && <Notice tone="error" className="mb-4"><b>Lỗi:</b> {q.error}</Notice>}
      <Card pad={false}>
        {!q.data ? (q.error ? null : <Loading />) : !q.data.length ? <div className="p-5"><Empty>Không có lời mời nào.</Empty></div> : (
          <table className="w-full text-sm">
            <thead><tr className={`text-left text-[11px] uppercase tracking-wide ${u.muted}`}>
              <th className="px-5 py-3 font-semibold">Nhóm</th><th className="px-3 py-3 font-semibold">Người mời</th>
              <th className="px-3 py-3 font-semibold">Thời gian</th><th className="px-5 py-3" />
            </tr></thead>
            <tbody>{q.data.map((i) => (
              <tr key={i.group} className={`border-t ${u.softBorder}`}>
                <td className={`px-5 py-3 font-bold ${u.text}`}>{i.group}</td>
                <td className={`px-3 py-3 ${u.text2}`}>{i.by}</td>
                <td className={`px-3 py-3 whitespace-nowrap ${u.text2}`}>{fmtTime(i.time)}</td>
                <td className="px-5 py-3"><div className="flex justify-end gap-2">
                  <Button variant="primary" icon={<Check className="w-3.5 h-3.5" />} onClick={() => decide(i.group, true)}>Đồng ý</Button>
                  <Button icon={<X className="w-3.5 h-3.5" />} onClick={() => decide(i.group, false)}>Từ chối</Button>
                </div></td>
              </tr>
            ))}</tbody>
          </table>
        )}
      </Card>
    </>
  );
};

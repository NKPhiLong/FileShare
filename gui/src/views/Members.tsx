import React, { useState } from 'react';
import { Check, X, UserMinus, LogOut, Send } from 'lucide-react';
import { Button, Card, Dialog, Empty, Input, Loading, Notice, PageHeader, Pill, useApi, useUi } from '../components/ui';
import { GroupSelect, PickGroupCard, useMyGroups } from '../components/GroupPicker';
import { errMsg, fmtTime, must, parse } from '../services/api';

/** MEMBER_LIST, REQUEST_LIST / APPROVE / REJECT, INVITE, KICK, LEAVE. */
export const MembersView: React.FC<{ group: string | null; me: string; onPick: (g: string) => void; onLeft: (msg: string) => void }> = ({ group, me, onPick, onLeft }) => {
  const mine = useMyGroups(group);
  const current = mine.data?.find((g) => g.name === group);
  if (!group || (mine.data && !current)) {
    return <><PageHeader title="Thành viên" /><PickGroupCard q={mine} onPick={onPick} stale={mine.data && group ? group : null} /></>;
  }
  return <Members key={group} group={group} me={me} groups={mine.data ?? []} onPick={onPick} onLeft={onLeft} />;
};

const Members: React.FC<{ group: string; me: string; groups: NonNullable<ReturnType<typeof useMyGroups>['data']>; onPick: (g: string) => void; onLeft: (msg: string) => void }> = ({ group, me, groups, onPick, onLeft }) => {
  const u = useUi();
  const mq = useApi(() => must('MEMBER_LIST', group).then(parse.members), [group], 10000);
  const isLeader = !!mq.data?.find((m) => m.user === me)?.leader;
  const rq = useApi(() => (isLeader ? must('REQUEST_LIST', group).then(parse.requests) : Promise.resolve([])), [group, isLeader], 10000);
  const [msg, setMsg] = useState<{ tone: 'good' | 'error'; text: string } | null>(null);
  const [invitee, setInvitee] = useState('');
  const [confirm, setConfirm] = useState<{ kind: 'kick' | 'leave'; user?: string } | null>(null);

  const run = async (fn: () => Promise<{ msg: string }>) => {
    try { setMsg({ tone: 'good', text: (await fn()).msg }); mq.reload(); rq.reload(); return true; }
    catch (e) { setMsg({ tone: 'error', text: errMsg(e) }); return false; }
  };
  const doConfirm = async () => {
    const c = confirm;
    setConfirm(null);
    if (!c) return;
    if (c.kind === 'kick' && c.user) await run(() => must('KICK', group, c.user!));
    if (c.kind === 'leave') {
      try { onLeft((await must('LEAVE', group)).msg); }
      catch (e) { setMsg({ tone: 'error', text: errMsg(e) }); }
    }
  };
  const others = (mq.data?.length ?? 0) > 1;

  return (
    <>
      <PageHeader title="Thành viên" badge={group}
        actions={<>
          <GroupSelect groups={groups} value={group} onPick={onPick} />
          <Button variant="danger" icon={<LogOut className="w-4 h-4" />} onClick={() => setConfirm({ kind: 'leave' })}>Rời nhóm</Button>
        </>} />
      {msg && <Notice tone={msg.tone} className="mb-4">{msg.text}</Notice>}
      {mq.error && <Notice tone="error" className="mb-4"><b>Lỗi:</b> {mq.error}</Notice>}

      <Card title={`Thành viên${mq.data ? ` (${mq.data.length})` : ''}`} pad={false} className="mb-6">
        {!mq.data ? (mq.error ? null : <Loading />) : (
          <table className="w-full text-sm">
            <thead><tr className={`text-left text-[11px] uppercase tracking-wide ${u.muted}`}>
              <th className="px-5 py-3 font-semibold">Tài khoản</th><th className="px-3 py-3 font-semibold">Vai trò</th>
              <th className="px-3 py-3 font-semibold">Tham gia lúc</th><th className="px-3 py-3 font-semibold">Trạng thái</th><th className="px-5 py-3" />
            </tr></thead>
            <tbody>{mq.data.map((m) => (
              <tr key={m.user} className={`border-t ${u.softBorder}`}>
                <td className={`px-5 py-3 font-bold ${u.text}`}>{m.user}{m.user === me && <span className={`font-normal ${u.muted}`}> (bạn)</span>}</td>
                <td className="px-3 py-3"><Pill tone={m.leader ? 'accent' : 'good'}>{m.leader ? 'Trưởng nhóm' : 'Thành viên'}</Pill></td>
                <td className={`px-3 py-3 whitespace-nowrap ${u.text2}`}>{fmtTime(m.joined)}</td>
                <td className="px-3 py-3"><Pill tone={m.online ? 'good' : 'neutral'}><span className={`w-1.5 h-1.5 rounded-full ${m.online ? 'bg-emerald-500' : 'bg-stone-400'}`} />{m.online ? 'Đang trực tuyến' : 'Ngoại tuyến'}</Pill></td>
                <td className="px-5 py-3 text-right">
                  {isLeader && m.user !== me && <Button variant="danger" icon={<UserMinus className="w-3.5 h-3.5" />} onClick={() => setConfirm({ kind: 'kick', user: m.user })}>Xóa khỏi nhóm</Button>}
                </td>
              </tr>
            ))}</tbody>
          </table>
        )}
      </Card>

      {isLeader && (
        <div className="grid lg:grid-cols-2 gap-6">
          <Card title={`Yêu cầu tham gia${rq.data ? ` (${rq.data.length})` : ''}`} pad={false}>
            {rq.error && <div className="p-5"><Notice tone="error">{rq.error}</Notice></div>}
            {!rq.data ? (rq.error ? null : <Loading />) : !rq.data.length ? <div className="p-5"><Empty>Không có yêu cầu nào đang chờ.</Empty></div> : rq.data.map((r) => (
              <div key={r.user} className={`flex items-center justify-between gap-3 px-5 py-3 border-b last:border-0 ${u.softBorder}`}>
                <div><div className={`text-sm font-bold ${u.text}`}>{r.user}</div><div className={`text-[11px] ${u.muted}`}>Gửi lúc {fmtTime(r.time)}</div></div>
                <div className="flex gap-2">
                  <Button variant="primary" icon={<Check className="w-3.5 h-3.5" />} onClick={() => run(() => must('REQUEST_APPROVE', group, r.user))}>Đồng ý</Button>
                  <Button icon={<X className="w-3.5 h-3.5" />} onClick={() => run(() => must('REQUEST_REJECT', group, r.user))}>Từ chối</Button>
                </div>
              </div>
            ))}
          </Card>
          <Card title="Mời thành viên">
            <form className="flex items-end gap-2" onSubmit={async (e) => { e.preventDefault(); if (await run(() => must('INVITE', group, invitee.trim()))) setInvitee(''); }}>
              <div className="flex-1"><Input label="Tài khoản được mời" value={invitee} onChange={(e) => setInvitee(e.target.value)} required /></div>
              <Button type="submit" variant="primary" className="!py-2.5" icon={<Send className="w-3.5 h-3.5" />}>Mời</Button>
            </form>
            <div className={`text-[11px] mt-2 ${u.muted}`}>Người được mời vào màn “Lời mời” để đồng ý hoặc từ chối.</div>
          </Card>
        </div>
      )}

      <Dialog open={!!confirm} onClose={() => setConfirm(null)} title={confirm?.kind === 'kick' ? 'Xóa thành viên' : 'Rời nhóm'}
        footer={<><Button onClick={() => setConfirm(null)}>Hủy</Button><Button variant="danger" onClick={doConfirm}>{confirm?.kind === 'kick' ? 'Xóa khỏi nhóm' : 'Rời nhóm'}</Button></>}>
        <div className={`text-sm ${u.text}`}>
          {confirm?.kind === 'kick'
            ? <>Xóa <b>{confirm.user}</b> khỏi nhóm <b>{group}</b>? Người này mất quyền truy cập ngay.</>
            : <>Rời nhóm <b>{group}</b>?{isLeader && (others
              ? ' Bạn là trưởng nhóm: quyền trưởng nhóm sẽ chuyển cho thành viên tham gia sớm nhất.'
              : ' Bạn là thành viên duy nhất nên server sẽ không cho rời nhóm.')}</>}
        </div>
      </Dialog>
    </>
  );
};

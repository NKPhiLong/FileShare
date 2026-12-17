import React, { useState } from 'react';
import { Activity, KeyRound } from 'lucide-react';
import { Button, Card, Field, Input, Loading, Notice, PageHeader, useApi } from '../components/ui';
import { errMsg, fmtTime, must, parse } from '../services/api';

const fmtDur = (s: number) => {
  const h = Math.floor(s / 3600), m = Math.floor((s % 3600) / 60);
  return h ? `${h} giờ ${m} phút` : m ? `${m} phút ${s % 60} giây` : `${s} giây`;
};

/** WHOAMI, PING, PASSWD. */
export const AccountView: React.FC<{ server: string }> = ({ server }) => {
  const q = useApi(() => must('WHOAMI').then(parse.kv), [], 5000);
  const [ping, setPing] = useState<{ tone: 'good' | 'error'; text: string } | null>(null);
  const [old, setOld] = useState('');
  const [pw, setPw] = useState('');
  const [pw2, setPw2] = useState('');
  const [msg, setMsg] = useState<{ tone: 'good' | 'error'; text: string } | null>(null);

  const doPing = async () => {
    try { const r = await must('PING'); setPing({ tone: 'good', text: `${r.msg} · khứ hồi ${r.ms?.toLocaleString('vi-VN', { maximumFractionDigits: 3 })} ms (cầu nối ↔ server)` }); }
    catch (e) { setPing({ tone: 'error', text: errMsg(e) }); }
  };
  const passwd = async (e: React.FormEvent) => {
    e.preventDefault();
    if (pw !== pw2) { setMsg({ tone: 'error', text: 'Hai lần nhập mật khẩu mới không khớp' }); return; }
    try { setMsg({ tone: 'good', text: (await must('PASSWD', old, pw)).msg }); setOld(''); setPw(''); setPw2(''); }
    catch (err) { setMsg({ tone: 'error', text: errMsg(err) }); }
  };

  return (
    <>
      <PageHeader title="Tài khoản" />
      <div className="grid lg:grid-cols-2 gap-6">
        <Card title="Phiên đăng nhập">
          {q.error && <Notice tone="error"><b>Lỗi:</b> {q.error}</Notice>}
          {!q.data ? (q.error ? null : <Loading />) : (
            <div className="grid sm:grid-cols-2 gap-4">
              <Field label="Tài khoản">{q.data.user}</Field>
              <Field label="Máy chủ">{server}</Field>
              <Field label="Mã phiên"><span className="font-mono">{q.data.session}</span></Field>
              <Field label="Địa chỉ server thấy"><span className="font-mono">{q.data.address}</span></Field>
              <Field label="Đăng nhập lúc">{q.data.login_time}</Field>
              <Field label="Thời gian trực tuyến">{fmtDur(+q.data.online_seconds)}</Field>
            </div>
          )}
          <div className="mt-5 flex flex-wrap items-center gap-3">
            <Button icon={<Activity className="w-4 h-4" />} onClick={doPing}>Kiểm tra kết nối (PING)</Button>
            {ping && <span className={`text-xs ${ping.tone === 'good' ? 'text-emerald-700' : 'text-rose-700'}`}>{ping.text}</span>}
          </div>
        </Card>
        <Card title="Đổi mật khẩu">
          <form onSubmit={passwd} className="space-y-3">
            <Input label="Mật khẩu hiện tại" type="password" value={old} onChange={(e) => setOld(e.target.value)} autoComplete="current-password" required />
            <Input label="Mật khẩu mới (4–64 ký tự)" type="password" value={pw} onChange={(e) => setPw(e.target.value)} autoComplete="new-password" required />
            <Input label="Nhập lại mật khẩu mới" type="password" value={pw2} onChange={(e) => setPw2(e.target.value)} autoComplete="new-password" required />
            {msg && <Notice tone={msg.tone}>{msg.text}</Notice>}
            <Button type="submit" variant="primary" icon={<KeyRound className="w-4 h-4" />}>Đổi mật khẩu</Button>
          </form>
        </Card>
      </div>
    </>
  );
};

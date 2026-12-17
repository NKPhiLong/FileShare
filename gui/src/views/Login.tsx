import React, { useEffect, useState } from 'react';
import { LogIn, UserPlus } from 'lucide-react';
import { Logo } from '../components/AppShell';
import { Button, Input, Notice, useUi } from '../components/ui';
import { api, errMsg } from '../services/api';

/** Đăng nhập (LOGIN) và đăng ký (REGISTER). Máy chủ: địa chỉ fs_server mà cầu nối sẽ kết nối TCP tới. */
export const LoginView: React.FC<{ defaultServer: string; notice: string | null; onLoggedIn: () => void }> = ({ defaultServer, notice, onLoggedIn }) => {
  const u = useUi();
  const [mode, setMode] = useState<'login' | 'register'>('login');
  const [server, setServer] = useState(() => localStorage.getItem('fileshare_server') ?? defaultServer);
  const [user, setUser] = useState('');
  const [pass, setPass] = useState('');
  const [pass2, setPass2] = useState('');
  const [msg, setMsg] = useState<{ tone: 'good' | 'error' | 'warn'; text: string } | null>(notice ? { tone: 'warn', text: notice } : null);
  const [sending, setSending] = useState(false);
  useEffect(() => { if (notice) setMsg({ tone: 'warn', text: notice }); }, [notice]);

  const submit = async (e: React.FormEvent) => {
    e.preventDefault();
    if (mode === 'register' && pass !== pass2) { setMsg({ tone: 'error', text: 'Hai lần nhập mật khẩu không khớp' }); return; }
    setSending(true); setMsg(null);
    try {
      localStorage.setItem('fileshare_server', server);
      if (mode === 'login') {
        const r = await api.login(server, user, pass);
        if (r.code === 200) { onLoggedIn(); return; }
        setMsg({ tone: 'error', text: `[${r.code}] ${r.msg}` });
      } else {
        const r = await api.register(server, user, pass);
        if (r.code === 200) { setMode('login'); setPass2(''); setMsg({ tone: 'good', text: `${r.msg}. Hãy đăng nhập.` }); }
        else setMsg({ tone: 'error', text: `[${r.code}] ${r.msg}` });
      }
    } catch (err) { setMsg({ tone: 'error', text: errMsg(err) }); }
    finally { setSending(false); }
  };
  const tabBtn = (m: 'login' | 'register', label: string) => (
    <button type="button" onClick={() => { setMode(m); setMsg(null); }} aria-pressed={mode === m}
      className={`flex-1 py-2 rounded-xl text-xs cursor-pointer border ${mode === m ? u.t.navActive : `border-transparent ${u.text2} ${u.hover}`}`}>{label}</button>
  );

  return (
    <div className="min-h-screen w-full flex items-center justify-center p-4" style={{ background: u.t.bgCanvas }}>
      <div className={`w-full max-w-sm rounded-2xl p-6 ${u.card}`}>
        <div className="flex items-center gap-3 mb-5">
          <Logo size={44} />
          <div>
            <div className={`font-extrabold text-lg tracking-tight leading-none ${u.text}`}>FILESHARE</div>
            <div className={`text-xs font-semibold mt-1 ${u.accent}`}>Chia sẻ file theo nhóm</div>
          </div>
        </div>
        <div className={`flex gap-1 p-1 rounded-2xl mb-4 ${u.soft}`}>{tabBtn('login', 'Đăng nhập')}{tabBtn('register', 'Đăng ký')}</div>
        <form onSubmit={submit} className="space-y-3">
          <Input label="Máy chủ (host:cổng)" value={server} onChange={(e) => setServer(e.target.value)} required />
          <Input label="Tài khoản" value={user} onChange={(e) => setUser(e.target.value)} autoComplete="username" required />
          <Input label="Mật khẩu" type="password" value={pass} onChange={(e) => setPass(e.target.value)}
            autoComplete={mode === 'login' ? 'current-password' : 'new-password'} required />
          {mode === 'register' && <Input label="Nhập lại mật khẩu" type="password" value={pass2} onChange={(e) => setPass2(e.target.value)} autoComplete="new-password" required />}
          {mode === 'register' && <div className={`text-[11px] ${u.muted}`}>Tài khoản 3–32 ký tự (chữ, số, dấu _), mật khẩu 4–64 ký tự.</div>}
          {msg && <Notice tone={msg.tone}>{msg.text}</Notice>}
          <Button type="submit" variant="primary" className="w-full !py-2.5" disabled={sending}
            icon={mode === 'login' ? <LogIn className="w-4 h-4" /> : <UserPlus className="w-4 h-4" />}>
            {mode === 'login' ? 'Đăng nhập' : 'Đăng ký'}
          </Button>
        </form>
      </div>
    </div>
  );
};

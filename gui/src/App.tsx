import React, { useEffect, useRef, useState } from 'react';
import { AppShell } from './components/AppShell';
import { Loading, Notice, useApi } from './components/ui';
import { TransferPanel, UploadProvider } from './components/transfer';
import { api, must, parse, setOnLost, type Status } from './services/api';
import { LoginView } from './views/Login';
import { GroupsView } from './views/Groups';
import { InvitesView } from './views/Invites';
import { FilesView } from './views/Files';
import { MembersView } from './views/Members';
import { AccountView } from './views/Account';

export type Tab = 'groups' | 'invites' | 'files' | 'members' | 'account';
const TABS: Tab[] = ['groups', 'invites', 'files', 'members', 'account'];
const fromHash = (): Tab => { const h = window.location.hash.slice(1) as Tab; return TABS.includes(h) ? h : 'groups'; };

export default function App() {
  const st = useApi(api.status, [], 2000);
  const [lostMsg, setLostMsg] = useState<string | null>(null);
  useEffect(() => { setOnLost((m) => { setLostMsg(m); st.reload(); }); }, []);   // eslint-disable-line react-hooks/exhaustive-deps
  // Đang đăng nhập mà cầu nối báo hết phiên (không phải do bấm Đăng xuất): báo lý do trên màn đăng nhập
  const wasIn = useRef(false);
  const loggingOut = useRef(false);
  const loggedIn = st.data?.loggedIn;
  useEffect(() => {
    if (loggedIn === undefined) return;
    if (wasIn.current && !loggedIn && !loggingOut.current && !lostMsg)
      setLostMsg('Phiên đăng nhập đã kết thúc: kết nối tới server đã đóng. Hãy đăng nhập lại.');
    if (loggedIn) loggingOut.current = false;
    wasIn.current = !!loggedIn;
  }, [loggedIn]);   // eslint-disable-line react-hooks/exhaustive-deps

  if (!st.data) {
    return st.error
      ? <div className="max-w-lg mx-auto p-8"><Notice tone="error"><b>Lỗi:</b> {st.error}</Notice></div>
      : <Loading />;
  }
  if (!st.data.loggedIn) {
    return <LoginView defaultServer={st.data.defaultServer} notice={lostMsg}
      onLoggedIn={() => { setLostMsg(null); st.reload(); }} />;
  }
  return <Workspace status={st.data} onLoggingOut={() => { loggingOut.current = true; }} onLoggedOut={() => st.reload()} />;
}

const Workspace: React.FC<{ status: Status; onLoggingOut: () => void; onLoggedOut: () => void }> = ({ status, onLoggingOut, onLoggedOut }) => {
  const user = status.user ?? '';
  const [tab, setTab] = useState<Tab>(fromHash);
  const [group, setGroupState] = useState<string | null>(() => sessionStorage.getItem(`fileshare_group_${user}`));
  useEffect(() => {
    const on = () => setTab(fromHash());
    window.addEventListener('hashchange', on);
    return () => window.removeEventListener('hashchange', on);
  }, []);
  const go = (t: Tab) => { window.location.hash = t; setTab(t); };
  const setGroup = (g: string | null) => {
    setGroupState(g);
    if (g) sessionStorage.setItem(`fileshare_group_${user}`, g); else sessionStorage.removeItem(`fileshare_group_${user}`);
  };
  const openGroup = (g: string, t: Tab) => { setGroup(g); go(t); };
  const [flash, setFlash] = useState<string | null>(null);   // thông báo mang sang màn khác (vd. sau khi rời nhóm)
  const inv = useApi(() => must('INVITE_LIST').then(parse.invites), [user], 15000);
  const logout = async () => { onLoggingOut(); try { await api.logout(); } finally { onLoggedOut(); } };

  let view: React.ReactNode;
  switch (tab) {
    case 'invites': view = <InvitesView onChanged={inv.reload} onOpen={openGroup} />; break;
    case 'files': view = <FilesView group={group} me={user} onPick={setGroup} onTab={go} busy={!!status.transfer} />; break;
    case 'members': view = <MembersView group={group} me={user} onPick={setGroup} onLeft={(m) => { setGroup(null); setFlash(m); go('groups'); }} />; break;
    case 'account': view = <AccountView server={status.server ?? ''} />; break;
    default: view = <GroupsView onOpen={openGroup} onTab={go} flash={flash} onFlashShown={() => setFlash(null)} />;
  }
  return (
    <UploadProvider>
      <AppShell tab={tab} onTab={go} user={user} server={status.server ?? ''} group={group}
        invites={inv.data?.length ?? 0} onLogout={logout}>{view}</AppShell>
      <TransferPanel transfer={status.transfer} />
    </UploadProvider>
  );
};

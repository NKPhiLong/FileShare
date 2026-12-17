import React, { useState } from 'react';
import { FolderOpen, Mail, UsersRound, UserRound, KeyRound, ChevronLeft, ChevronRight, Menu, X, LogOut, Share2 } from 'lucide-react';
import { useTheme } from '../theme';
import type { Tab } from '../App';

interface NavItem { id: Tab; label: string; icon: React.ElementType; badge?: number }
interface NavGroup { title: string; items: NavItem[] }

export const NAV: NavGroup[] = [
  { title: 'Nhóm', items: [
    { id: 'groups', label: 'Danh sách nhóm', icon: UsersRound },
    { id: 'invites', label: 'Lời mời', icon: Mail },
  ] },
  { title: 'Nhóm đang chọn', items: [
    { id: 'files', label: 'Tệp và thư mục', icon: FolderOpen },
    { id: 'members', label: 'Thành viên', icon: UserRound },
  ] },
  { title: 'Tài khoản', items: [{ id: 'account', label: 'Tài khoản', icon: KeyRound }] },
];

export const TAB_LABEL = Object.fromEntries(NAV.flatMap((g) => g.items.map((i) => [i.id, i.label]))) as Record<Tab, string>;

const Logo: React.FC<{ size?: number }> = ({ size = 36 }) => {
  const { themeConfig: t } = useTheme();
  return (
    <div className="rounded-xl border border-white/20 flex items-center justify-center text-white shadow-xs shrink-0"
         style={{ background: t.gradient, width: size, height: size }}>
      <Share2 className="w-5 h-5" />
    </div>
  );
};
export { Logo };

export const AppShell: React.FC<{
  tab: Tab; onTab: (t: Tab) => void; user: string; server: string; group: string | null; invites: number;
  onLogout: () => void; children: React.ReactNode;
}> = ({ tab, onTab, user, server, group, invites, onLogout, children }) => {
  const { themeConfig: t, sidebarCollapsed, setSidebarCollapsed } = useTheme();
  const [mobileOpen, setMobileOpen] = useState(false);
  const collapsed = sidebarCollapsed && !mobileOpen;
  const idle = 'text-[#5C5248] hover:text-[#231B15] hover:bg-[#F2ECE3]';
  const iconIdle = 'text-[#8C827A]';
  const border = 'border-[#E8E1D5]';
  const go = (id: Tab) => { onTab(id); setMobileOpen(false); };
  const inGroup = tab === 'files' || tab === 'members';

  return (
    <div className="h-screen w-full flex overflow-hidden" style={{ background: t.bgCanvas }}>
      {mobileOpen && <div className="fixed inset-0 bg-black/40 z-40 md:hidden" onClick={() => setMobileOpen(false)} />}

      <aside className={`fixed inset-y-0 left-0 z-50 md:static flex flex-col transition-all duration-300 shrink-0 w-72 border-r ${border}
        ${sidebarCollapsed ? 'md:w-[72px]' : 'md:w-64'} ${mobileOpen ? 'translate-x-0 shadow-2xl' : '-translate-x-full md:translate-x-0'}`}
        style={{ background: t.sidebarBg }}>
        {/* Brand */}
        <div className={`h-16 relative flex items-center border-b ${border} ${collapsed ? 'md:justify-center' : 'justify-between px-4'}`}>
          {!collapsed ? (
            <>
              <button onClick={() => go('groups')} className="flex items-center gap-3 cursor-pointer group text-left">
                <Logo />
                <div>
                  <div className={`font-extrabold text-base tracking-tight leading-none ${t.textPrimary}`}>FILESHARE</div>
                  <div className={`text-[11px] font-semibold mt-1 leading-tight ${t.accentText}`}>Chia sẻ file theo nhóm</div>
                </div>
              </button>
              <button onClick={() => setMobileOpen(false)} className={`p-1.5 rounded-lg md:hidden ml-auto cursor-pointer ${idle}`} title="Đóng"><X className="w-5 h-5" /></button>
              <button onClick={() => setSidebarCollapsed(true)} className={`p-1.5 rounded-lg ml-auto hidden md:flex cursor-pointer ${idle}`} title="Thu gọn thanh bên"><ChevronLeft className="w-4 h-4" /></button>
            </>
          ) : (
            <>
              <button onClick={() => go('groups')} className="cursor-pointer" title="FILESHARE"><Logo /></button>
              <button onClick={() => setSidebarCollapsed(false)} title="Mở rộng thanh bên"
                className="absolute -right-3 top-5 w-6 h-6 rounded-full border shadow-xs flex items-center justify-center cursor-pointer z-50 bg-white border-[#DFD5C4] text-[#796E64] hover:text-[#C25E3E]">
                <ChevronRight className="w-3.5 h-3.5" />
              </button>
            </>
          )}
        </div>

        {/* Nav */}
        <nav className="flex-1 px-3 py-3 space-y-4 overflow-y-auto">
          {NAV.map((g) => (
            <div key={g.title}>
              {!collapsed && (
                <div className={`flex items-center gap-2 px-3 mb-1.5 text-[10px] font-bold uppercase tracking-wider ${t.textMuted}`}>
                  <span className="truncate">{g.title}</span>
                  {g.title === 'Nhóm đang chọn' && group && <span className={`normal-case tracking-normal text-[10px] font-bold px-1.5 rounded-md truncate ${t.accentBadgeBg}`}>{group}</span>}
                </div>
              )}
              <div className="space-y-1">
                {g.items.map((it0) => {
                  const it = it0.id === 'invites' ? { ...it0, badge: invites } : it0;
                  const active = tab === it.id;
                  const Icon = it.icon;
                  return (
                    <button key={it.id} onClick={() => go(it.id)} title={collapsed ? it.label : undefined} aria-current={active ? 'page' : undefined}
                      className={`w-full flex items-center gap-3 px-3 py-2.5 rounded-xl text-xs font-semibold transition-all text-left cursor-pointer border border-transparent ${collapsed ? 'md:justify-center md:px-0' : ''} ${active ? t.navActive : idle}`}>
                      <span className="relative">
                        <Icon className={`w-4 h-4 shrink-0 ${active ? t.accentText : iconIdle}`} />
                        {collapsed && !!it.badge && <span className="absolute -top-1.5 -right-1.5 w-2 h-2 rounded-full bg-rose-500" />}
                      </span>
                      {!collapsed && <span className="truncate flex-1">{it.label}</span>}
                      {!collapsed && !!it.badge && <span className="text-[10px] font-bold px-1.5 rounded-md bg-rose-500 text-white">{it.badge}</span>}
                    </button>
                  );
                })}
              </div>
            </div>
          ))}
        </nav>

        {/* Footer: kết nối tới server */}
        <div className={`border-t ${border} p-3`}>
          <button onClick={() => go('account')} title={`${user} · ${server}`}
            className={`w-full flex items-center gap-2 px-3 py-2 rounded-xl text-[11px] cursor-pointer ${collapsed ? 'md:justify-center md:px-0' : ''} ${idle}`}>
            <span className="w-2 h-2 rounded-full bg-emerald-500 shrink-0" />
            {!collapsed && <span className="truncate">{user} · {server}</span>}
          </button>
        </div>
      </aside>

      {/* Main */}
      <div className="flex-1 flex flex-col h-full overflow-hidden min-w-0">
        <header className={`h-16 px-4 sm:px-6 lg:px-8 flex items-center justify-between gap-3 shrink-0 border-b backdrop-blur-md ${border}`} style={{ background: t.headerBg }}>
          <div className="flex items-center gap-2 min-w-0">
            <button onClick={() => setMobileOpen(true)} className={`p-2 rounded-xl border md:hidden cursor-pointer ${border} ${idle}`} title="Mở menu"><Menu className="w-4 h-4" /></button>
            <div className={`text-xs flex items-center gap-2 min-w-0 ${t.textMuted}`}>
              <span className="hidden sm:inline shrink-0">FileShare</span>
              <span className="hidden sm:inline">›</span>
              {inGroup && group && <><span className="hidden sm:inline truncate">{group}</span><span className="hidden sm:inline">›</span></>}
              <span className={`font-bold truncate ${t.accentText}`}>{TAB_LABEL[tab]}</span>
            </div>
          </div>
          <div className="flex items-center gap-2 shrink-0">
            <span className={`hidden md:inline-flex items-center gap-1.5 text-[11px] px-2.5 py-1.5 rounded-lg border ${border} ${t.textSecondary}`}>
              <UserRound className="w-3.5 h-3.5" /> {user}
            </span>
            <button onClick={onLogout} className={`inline-flex items-center gap-1.5 px-3.5 py-2 rounded-xl text-xs cursor-pointer ${t.secondaryBtn}`}>
              <LogOut className="w-4 h-4" /><span className="hidden sm:inline">Đăng xuất</span>
            </button>
          </div>
        </header>
        <main className="flex-1 overflow-y-auto">
          <div className="max-w-[1400px] mx-auto px-4 sm:px-6 lg:px-8 py-6">{children}</div>
        </main>
      </div>
    </div>
  );
};

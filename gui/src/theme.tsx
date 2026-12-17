import React, { createContext, useContext, useState } from 'react';

/** Theme "Cát Ấm & Đất Nung" (warm-sand) lấy nguyên từ giao diện mẫu. */
export const THEME = {
  isLight: true,
  bgCanvas: '#F9F6F0',
  sidebarBg: '#FAF7F2',
  headerBg: '#FAF7F2',
  cardBg: 'bg-white',
  accentText: 'text-[#C25E3E]',
  accentBadgeBg: 'bg-[#FDF3EF] text-[#C25E3E] border border-[#E8C2B3]',
  accentIconBg: 'bg-[#FDF3EF] border border-[#E8C2B3] text-[#C25E3E] shadow-xs',
  textPrimary: 'text-[#231B15]',
  textSecondary: 'text-[#5C5248]',
  textMuted: 'text-[#8C827A]',
  primaryBtn: 'workspace-primary-btn text-white font-bold shadow-xs',
  secondaryBtn: 'bg-white hover:bg-[#F5EFEB] text-[#231B15] border border-[#DDD5C7] font-semibold',
  stepperActive: 'workspace-primary-btn text-white font-bold shadow-xs',
  navActive: 'bg-[#FDF3EF] text-[#C25E3E] border border-[#E8C2B3] font-bold shadow-xs',
  gradient: 'linear-gradient(135deg, #C25E3E 0%, #A3482B 100%)',
};

interface ThemeCtx { sidebarCollapsed: boolean; setSidebarCollapsed: (v: boolean) => void }
const Ctx = createContext<ThemeCtx>({ sidebarCollapsed: false, setSidebarCollapsed: () => {} });

export const ThemeProvider: React.FC<{ children: React.ReactNode }> = ({ children }) => {
  const [sidebarCollapsed, set] = useState<boolean>(() => {
    try { return localStorage.getItem('fileshare_sidebar') === 'true'; } catch { return false; }
  });
  const setSidebarCollapsed = (v: boolean) => {
    set(v);
    try { localStorage.setItem('fileshare_sidebar', String(v)); } catch { /* bỏ qua */ }
  };
  return <Ctx.Provider value={{ sidebarCollapsed, setSidebarCollapsed }}>{children}</Ctx.Provider>;
};

export const useTheme = () => ({ ...useContext(Ctx), themeConfig: THEME, isLight: true });

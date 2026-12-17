import React from 'react';
import { useTheme } from '../theme';
import { ApiError } from '../services/api';

/** Bộ class dùng chung, lấy từ giao diện mẫu (theme sáng). */
export function useUi() {
  const { themeConfig: t, isLight } = useTheme();
  return {
    t,
    isLight,
    card: 'bg-white border border-[#E8E1D5] shadow-xs',
    soft: 'bg-[#F5EFE6]',
    softBorder: 'border-[#E8E1D5]',
    hover: 'hover:bg-[#F7F1E8]',
    input: 'bg-white border border-[#DDD5C7] text-[#231B15] placeholder:text-[#A79C90] focus:border-[#C25E3E]',
    text: t.textPrimary,
    text2: t.textSecondary,
    muted: t.textMuted,
    accent: t.accentText,
  };
}

export const Card: React.FC<{ className?: string; children: React.ReactNode; title?: React.ReactNode; action?: React.ReactNode; pad?: boolean }> = ({ className = '', children, title, action, pad = true }) => {
  const u = useUi();
  return (
    <section className={`rounded-2xl ${u.card} ${className}`}>
      {title && (
        <header className={`flex items-center justify-between gap-3 px-5 py-3.5 border-b ${u.softBorder}`}>
          <h3 className={`text-sm font-bold tracking-tight ${u.text}`}>{title}</h3>
          {action}
        </header>
      )}
      <div className={pad ? 'p-5' : ''}>{children}</div>
    </section>
  );
};

export const PageHeader: React.FC<{ title: string; desc?: React.ReactNode; actions?: React.ReactNode; badge?: string }> = ({ title, desc, actions, badge }) => {
  const u = useUi();
  return (
    <div className="flex flex-col gap-3 md:flex-row md:items-end md:justify-between mb-6">
      <div className="min-w-0">
        <div className="flex items-center gap-2">
          <h1 className={`text-2xl font-extrabold tracking-tight ${u.text}`}>{title}</h1>
          {badge && <span className={`text-[10px] font-bold px-2 py-0.5 rounded-full ${u.t.accentBadgeBg}`}>{badge}</span>}
        </div>
        {desc && <p className={`text-sm mt-1 max-w-3xl ${u.text2}`}>{desc}</p>}
      </div>
      {actions && <div className="flex flex-wrap gap-2 shrink-0">{actions}</div>}
    </div>
  );
};

type BtnVariant = 'primary' | 'secondary' | 'ghost' | 'danger';
export const Button: React.FC<React.ButtonHTMLAttributes<HTMLButtonElement> & { variant?: BtnVariant; icon?: React.ReactNode }> = ({ variant = 'secondary', icon, className = '', children, ...rest }) => {
  const u = useUi();
  const v = {
    primary: u.t.primaryBtn,
    secondary: u.t.secondaryBtn,
    ghost: `${u.text2} ${u.hover}`,
    danger: 'bg-white hover:bg-rose-50 text-rose-700 border border-rose-200 font-semibold',
  }[variant];
  return (
    <button {...rest} className={`inline-flex items-center justify-center gap-2 px-3.5 py-2 rounded-xl text-xs transition-all cursor-pointer disabled:opacity-40 disabled:cursor-not-allowed ${v} ${className}`}>
      {icon}{children}
    </button>
  );
};

export const Pill: React.FC<{ children: React.ReactNode; tone?: 'accent' | 'neutral' | 'good' | 'bad' | 'warn' | 'info'; className?: string; title?: string }> = ({ children, tone = 'neutral', className = '', title }) => {
  const u = useUi();
  const map = {
    accent: u.t.accentBadgeBg,
    neutral: 'bg-[#F2ECE3] text-[#5C5248] border border-[#E8E1D5]',
    good: 'bg-emerald-50 text-emerald-700 border border-emerald-200',
    bad: 'bg-rose-50 text-rose-700 border border-rose-200',
    warn: 'bg-amber-50 text-amber-700 border border-amber-200',
    info: 'bg-sky-50 text-sky-700 border border-sky-200',
  };
  return <span title={title} className={`inline-flex items-center gap-1 px-2 py-0.5 rounded-md text-[10px] font-semibold whitespace-nowrap ${map[tone]} ${className}`}>{children}</span>;
};

export const ProgressBar: React.FC<{ parts: { value: number; cls: string; label?: string }[]; height?: string; className?: string }> = ({ parts, height = 'h-2', className = '' }) => {
  const u = useUi();
  const total = parts.reduce((s, p) => s + p.value, 0) || 1;
  return (
    <div className={`w-full ${height} rounded-full overflow-hidden flex ${u.soft} ${className}`}>
      {parts.map((p, i) => <div key={i} title={p.label ? `${p.label}: ${p.value}` : undefined} className={p.cls} style={{ width: `${(p.value / total) * 100}%` }} />)}
    </div>
  );
};

export const Empty: React.FC<{ children: React.ReactNode }> = ({ children }) => {
  const u = useUi();
  return <div className={`text-sm text-center py-10 rounded-xl border border-dashed ${u.softBorder} ${u.muted}`}>{children}</div>;
};

/** Ô thông báo (thông tin / lỗi). */
export const Notice: React.FC<{ children: React.ReactNode; tone?: 'info' | 'error' | 'warn' | 'good'; className?: string }> = ({ children, tone = 'info', className = '' }) => {
  const cls = {
    info: 'border-[#E8C2B3] bg-[#FDF3EF] text-[#8A4128]',
    error: 'border-rose-200 bg-rose-50 text-rose-700',
    warn: 'border-amber-200 bg-amber-50 text-amber-800',
    good: 'border-emerald-200 bg-emerald-50 text-emerald-700',
  }[tone];
  return <div role={tone === 'error' ? 'alert' : 'status'} className={`text-xs rounded-xl px-3 py-2 border ${cls} ${className}`}>{children}</div>;
};

export const Loading: React.FC = () => {
  const u = useUi();
  return <div className={`text-sm py-16 text-center ${u.muted}`}>Đang tải…</div>;
};

export const Field: React.FC<{ label: string; children: React.ReactNode }> = ({ label, children }) => {
  const u = useUi();
  return (
    <div>
      <div className={`text-[11px] font-semibold uppercase tracking-wide mb-1 ${u.muted}`}>{label}</div>
      <div className={`text-sm whitespace-pre-line break-all ${u.text}`}>{children}</div>
    </div>
  );
};

/** Ô nhập có nhãn. */
export const Input: React.FC<React.InputHTMLAttributes<HTMLInputElement> & { label: string }> = ({ label, className = '', ...rest }) => {
  const u = useUi();
  return (
    <label className="block">
      <span className={`block text-[11px] font-semibold uppercase tracking-wide mb-1 ${u.muted}`}>{label}</span>
      <input {...rest} className={`w-full rounded-xl px-3 py-2 text-sm outline-none ${u.input} ${className}`} />
    </label>
  );
};

/** Hộp thoại giữa màn hình (cùng kiểu với Drawer của mẫu). */
export const Dialog: React.FC<{ open: boolean; onClose: () => void; title: React.ReactNode; children: React.ReactNode; footer?: React.ReactNode }> = ({ open, onClose, title, children, footer }) => {
  const u = useUi();
  if (!open) return null;
  return (
    <div className="fixed inset-0 z-[60] flex items-center justify-center p-4" role="dialog" aria-modal="true">
      <div className="absolute inset-0 bg-black/30" onClick={onClose} />
      <div className="relative w-full max-w-md rounded-2xl shadow-2xl bg-[#FAF7F2]">
        <header className={`flex items-center justify-between gap-3 px-5 h-14 border-b ${u.softBorder}`}>
          <div className={`text-sm font-bold truncate ${u.text}`}>{title}</div>
          <button onClick={onClose} className={`text-xs px-2 py-1 rounded-lg cursor-pointer ${u.text2} ${u.hover}`}>Đóng ✕</button>
        </header>
        <div className="p-5 space-y-4">{children}</div>
        {footer && <footer className={`flex justify-end gap-2 px-5 py-3.5 border-t ${u.softBorder}`}>{footer}</footer>}
      </div>
    </div>
  );
};

/** Gọi API có trạng thái tải/lỗi, tự tải lại theo chu kỳ (pollMs) và reload() thủ công. */
export function useApi<T>(fn: () => Promise<T>, deps: React.DependencyList = [], pollMs?: number) {
  const [data, setData] = React.useState<T | null>(null);
  const [error, setError] = React.useState<string | null>(null);
  const [loading, setLoading] = React.useState(true);
  const [tick, setTick] = React.useState(0);
  const has = React.useRef(false);
  React.useEffect(() => {
    let alive = true;
    fn().then((v) => { if (alive) { has.current = true; setData(v); setError(null); setLoading(false); } })
      .catch((e: Error) => {
        if (!alive) return;
        if (e instanceof ApiError && e.busy && has.current) return;   // đang truyền file: giữ dữ liệu cũ
        setError(e.message); setLoading(false);
      });
    return () => { alive = false; };
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [...deps, tick]);
  React.useEffect(() => {
    if (!pollMs) return;
    const h = window.setInterval(() => { if (!document.hidden) setTick((t) => t + 1); }, pollMs);
    return () => window.clearInterval(h);
  }, [pollMs]);
  return { data, error, loading, reload: () => setTick((t) => t + 1), setData };
}

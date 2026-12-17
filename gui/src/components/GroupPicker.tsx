import React from 'react';
import { Card, Empty, Loading, Notice, useApi, useUi } from './ui';
import { must, parse, type Group } from '../services/api';
import { ROLE } from '../views/Groups';

/** Nhóm bạn đang tham gia (vai trò trưởng nhóm hoặc thành viên), lấy từ GROUP_LIST. */
export function useMyGroups(dep: unknown) {
  return useApi(() => must('GROUP_LIST').then((r) => parse.groups(r).filter((g) => g.role === 'leader' || g.role === 'member')), [dep]);
}

/** Ô chọn nhóm ở đầu màn Tệp / Thành viên. */
export const GroupSelect: React.FC<{ groups: Group[]; value: string; onPick: (g: string) => void }> = ({ groups, value, onPick }) => {
  const u = useUi();
  return (
    <select value={value} onChange={(e) => onPick(e.target.value)} aria-label="Nhóm"
      className={`rounded-xl px-3 py-2 text-xs font-semibold outline-none cursor-pointer ${u.input}`}>
      {groups.map((g) => <option key={g.name} value={g.name}>{g.name} · {ROLE[g.role].label}</option>)}
    </select>
  );
};

/** Chưa chọn nhóm (hoặc nhóm đã chọn không còn tham gia): liệt kê nhóm để chọn. */
export const PickGroupCard: React.FC<{ q: ReturnType<typeof useMyGroups>; onPick: (g: string) => void; stale?: string | null }> = ({ q, onPick, stale }) => {
  const u = useUi();
  return (
    <Card title="Chọn nhóm">
      {stale && <Notice tone="warn" className="mb-3">Bạn không còn là thành viên của nhóm “{stale}”.</Notice>}
      {q.error && <Notice tone="error"><b>Lỗi:</b> {q.error}</Notice>}
      {!q.data ? (q.error ? null : <Loading />) : !q.data.length ? <Empty>Bạn chưa tham gia nhóm nào. Vào “Danh sách nhóm” để tạo nhóm hoặc xin vào nhóm.</Empty> : (
        <div className="grid sm:grid-cols-2 lg:grid-cols-3 gap-3">
          {q.data.map((g) => (
            <button key={g.name} onClick={() => onPick(g.name)} className={`text-left rounded-xl p-4 border cursor-pointer ${u.softBorder} ${u.hover}`}>
              <div className={`text-sm font-bold ${u.text}`}>{g.name}</div>
              <div className={`text-xs mt-1 ${u.text2}`}>{ROLE[g.role].label} · {g.members} thành viên</div>
            </button>
          ))}
        </div>
      )}
    </Card>
  );
};

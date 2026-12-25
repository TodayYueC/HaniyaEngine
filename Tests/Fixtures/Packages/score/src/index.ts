import { definePackage, ext, type EntityId, type SavedPointer } from "@haniya/engine";
import { wordFor } from "test-words";

const totals = new Map<EntityId, number>();
export function addScore(entity: EntityId, points: number): string {
  const total = ext.score_add(entity, points);
  totals.set(entity, total);
  return wordFor(total);
}
export const scoreOf = (entity: EntityId): number => totals.get(entity) ?? 0;

definePackage("@test/score", {
  state(question?: { over?: number; of?: { entity: EntityId } }) {
    if (question?.of) return { total: scoreOf(question.of.entity) };
    return { players: [...totals].filter(([, total]) => total > (question?.over ?? -1)).map(([entity, total]) => ({ entity, total })) };
  },
  capture: (_ctx, keep) => [...totals].map(([entity, total]) => ({ entity: keep(entity), total })),
  restore(_ctx, kept: readonly { entity: SavedPointer; total: number }[], find) {
    ext.score_clear();
    totals.clear();
    for (const { entity, total } of kept) {
      const found = find(entity);
      if (found !== null) addScore(found, total);
    }
  },
});

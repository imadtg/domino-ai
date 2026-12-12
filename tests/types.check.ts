import type * as PublicApi from "../index.d.ts";
import type * as EntryApi from "../src/entry.ts";

// Bidirectional compile-time parity check on the public surface so index.d.ts never drifts from src/entry.ts
type PublicSurface<T> = { [K in keyof T]: T[K] };
type AssertAssignable<To, _From extends To> = true;

type EntryEngine = Awaited<ReturnType<typeof EntryApi.createEngine>>;
type EntryDefaultEngine = Awaited<ReturnType<typeof EntryApi.default>>;
type EntryStaticEngine = Awaited<
  ReturnType<typeof EntryApi.DominoEngine.create>
>;
type PublicEngine = PublicApi.DominoEngine;

type _EngineToPublic = AssertAssignable<
  PublicSurface<PublicEngine>,
  PublicSurface<EntryEngine>
>;
type _EngineFromPublic = AssertAssignable<
  PublicSurface<EntryEngine>,
  PublicSurface<PublicEngine>
>;
type _DefaultReturnToPublic = AssertAssignable<
  PublicSurface<PublicEngine>,
  PublicSurface<EntryDefaultEngine>
>;
type _StaticReturnToPublic = AssertAssignable<
  PublicSurface<PublicEngine>,
  PublicSurface<EntryStaticEngine>
>;
type _DefaultParamsToPublic = AssertAssignable<
  Parameters<typeof PublicApi.default>,
  Parameters<typeof EntryApi.default>
>;
type _DefaultParamsFromPublic = AssertAssignable<
  Parameters<typeof EntryApi.default>,
  Parameters<typeof PublicApi.default>
>;
type _CreateParamsToPublic = AssertAssignable<
  Parameters<typeof PublicApi.createEngine>,
  Parameters<typeof EntryApi.createEngine>
>;
type _CreateParamsFromPublic = AssertAssignable<
  Parameters<typeof EntryApi.createEngine>,
  Parameters<typeof PublicApi.createEngine>
>;
type _StaticCreateParamsToPublic = AssertAssignable<
  Parameters<typeof PublicApi.DominoEngine.create>,
  Parameters<typeof EntryApi.DominoEngine.create>
>;
type _StaticCreateParamsFromPublic = AssertAssignable<
  Parameters<typeof EntryApi.DominoEngine.create>,
  Parameters<typeof PublicApi.DominoEngine.create>
>;

// Helper type parity
type _GameSetupToPublic = AssertAssignable<
  PublicApi.GameSetup,
  EntryApi.GameSetup
>;
type _GameSetupFromPublic = AssertAssignable<
  EntryApi.GameSetup,
  PublicApi.GameSetup
>;
type _AiSearchResultToPublic = AssertAssignable<
  PublicApi.AiSearchResult,
  EntryApi.AiSearchResult
>;
type _AiSearchResultFromPublic = AssertAssignable<
  EntryApi.AiSearchResult,
  PublicApi.AiSearchResult
>;
type _ProgressToPublic = AssertAssignable<
  PublicApi.IterativeDeepeningProgressInfo,
  EntryApi.IterativeDeepeningProgressInfo
>;
type _ProgressFromPublic = AssertAssignable<
  EntryApi.IterativeDeepeningProgressInfo,
  PublicApi.IterativeDeepeningProgressInfo
>;
type _OptionsToPublic = AssertAssignable<
  PublicApi.EngineOptions,
  EntryApi.EngineOptions
>;
type _OptionsFromPublic = AssertAssignable<
  EntryApi.EngineOptions,
  PublicApi.EngineOptions
>;

// Structural compatibility check with domino-vis extended shapes
type VisPiece = PublicApi.Piece & { origin?: number | "boneyard" };
type VisGameSetup = PublicApi.GameSetup & { snake?: unknown };

const _visPiece: PublicApi.Piece = {
  left: 6,
  right: 5,
  origin: 1,
} as VisPiece;
const _visSetup: PublicApi.GameSetup = {
  turn: 1,
  hands: [
    { pieces: [], count: 7 },
    { pieces: [{ piece: _visPiece, presence: "certain" }], count: 7 },
  ],
  boneyard: { pieces: [], count: 14 },
  snake: null,
} as VisGameSetup;

void _visPiece;
void _visSetup;
export type {
  _EngineToPublic,
  _EngineFromPublic,
  _DefaultReturnToPublic,
  _StaticReturnToPublic,
  _DefaultParamsToPublic,
  _DefaultParamsFromPublic,
  _CreateParamsToPublic,
  _CreateParamsFromPublic,
  _StaticCreateParamsToPublic,
  _StaticCreateParamsFromPublic,
  _GameSetupToPublic,
  _GameSetupFromPublic,
  _AiSearchResultToPublic,
  _AiSearchResultFromPublic,
  _ProgressToPublic,
  _ProgressFromPublic,
  _OptionsToPublic,
  _OptionsFromPublic,
};

import type * as PublicApi from "../index.d.ts";
import type * as EntryApi from "../src/entry.ts";

// index.d.ts is handwritten, so verify its public surface matches src/entry.ts both ways
type PublicSurface<T> = { [K in keyof T]: T[K] };
type AssertAssignable<To, _From extends To> = true;

type EntryEngine = Awaited<ReturnType<typeof EntryApi.createEngine>>;
type PublicEngine = PublicApi.DominoEngine;

export type _EngineToPublic = AssertAssignable<
  PublicSurface<PublicEngine>,
  PublicSurface<EntryEngine>
>;
export type _EngineFromPublic = AssertAssignable<
  PublicSurface<EntryEngine>,
  PublicSurface<PublicEngine>
>;
export type _SetupParity = AssertAssignable<
  PublicApi.GameSetup,
  EntryApi.GameSetup
>;

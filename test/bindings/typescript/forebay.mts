import { readFileSync } from "node:fs";
import { coreLibraryPath, given, standardLibraryPath, weivelModule } from "./weivel.mts";

export const forebayLibraryPath = given("SPISOR_BINDINGS_LIBRARY");
const declarationPath = given("SPISOR_BINDINGS_DECLARATION");
export const routingServiceId = "forebay.flow.0";

const { Host } = await weivelModule("host");
const { EdgeSource } = await weivelModule("core");
const { loadStandard } = await weivelModule("standard");

export interface Bound {
  readonly [operation: string]: (argument?: object) => Promise<unknown>;
}

export interface Declaration {
  readonly describedBy?: string;
}

/** forebay-library loaded on a host given the standard as its reader, its routing definition bound from the library's text. */
export interface OpenedForebay {
  readonly declaration: Declaration;
  readonly routing: Bound;
  close(): Promise<void>;
}

/** Loads forebay-library from its declaration as any host does. */
export async function openForebay(): Promise<OpenedForebay> {
  const standard = loadStandard(standardLibraryPath);
  const host = Host.create({
    edgeSource: EdgeSource.Capabilities,
    coreLibraryPath,
    contractsReader: standard,
    log: { debug() {}, info() {}, warn() {}, error() {} },
  });
  const read = standard.readLibrary(readFileSync(declarationPath, "utf8"));
  if (read.value === undefined) {
    throw new Error(`the standard refused forebay-library's declaration: ${read.refusal?.detail}`);
  }
  const declaration = read.value as Declaration;
  const described = host.loadLibrary(declaration, forebayLibraryPath).described as ReadonlyMap<string, Bound>;
  return {
    declaration,
    routing: described.get(routingServiceId)!,
    async close() {
      await host.destroy();
    },
  };
}

/** What the library's own text says, read through the standard; its descriptions are valid until `release` is called. */
export function readForebayContracts(text: string): { named(id: string): { description: object; answeredBy: string | null } | undefined; release(): void } {
  const read = loadStandard(standardLibraryPath).readContracts(Buffer.from(text, "utf8"));
  if (read.value === undefined) {
    throw new Error(`the standard refused forebay-library's text: ${read.refusal?.detail}`);
  }
  return read.value;
}

import type { ToolContext } from "./types.js";
export declare function resolveModMetaPath(modName: string, ctx: ToolContext): Promise<string>;
export declare function resolveModsDir(ctx: ToolContext): Promise<string>;
export declare function resolveReadProfile(ctx: ToolContext, requested?: unknown): Promise<{
    profile: string;
    profileDir: string;
}>;
export declare function resolveProfileDir(ctx: ToolContext, profile?: string): string;

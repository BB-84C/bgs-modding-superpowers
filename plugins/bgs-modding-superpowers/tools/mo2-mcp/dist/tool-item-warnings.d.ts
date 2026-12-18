export type ToolItemKind = "executable" | "batch_wrapper" | "missing" | "unknown";
export interface WrapperLaunch {
    binary: string;
    arguments: string;
}
export interface ToolItemClassification {
    kind: ToolItemKind;
    binary: string;
    exists: boolean;
    /** Decoded form of `binary` when the ini used \xHHHH escapes for non-ASCII. */
    decoded_binary?: string;
    /** For a .bat/.cmd wrapper: the real program read out of the wrapper file. */
    wrapper_launch: WrapperLaunch | null;
    warnings: string[];
}
/**
 * MO2 stores non-ASCII path segments as `\xHHHH` escapes in ModOrganizer.ini
 * (measured on the Classic instance: the Nemesis tool item's folder name is a run
 * of `\x590d\x4ec7...`). Comparing the raw value against the filesystem therefore
 * reports existing binaries as missing, so decode before the existence check.
 */
export declare function decodeIniPath(path: string): string;
/**
 * Read a .bat/.cmd wrapper and return the real program it invokes.
 * Returns null when the file cannot be read or contains no `.exe` token.
 */
export declare function readWrapperLaunch(wrapperPath: string): Promise<WrapperLaunch | null>;
export declare function classifyToolItem(title: string, binary: string): Promise<ToolItemClassification>;

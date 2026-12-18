export interface LaunchedProcess {
    pid: number;
    parentPid: number | null;
    name: string;
    path: string | null;
    startedAt: string | null;
}
export interface LaunchEvidence {
    checked: boolean;
    launched: LaunchedProcess[];
    error?: string;
}
type EvidenceRunner = (psScript: string) => Promise<string>;
/** Test seam: replace the process-list probe. */
export declare function _setEvidenceRunnerForTests(replacement: EvidenceRunner | null): void;
export interface FindStartedOptions {
    /** Only processes whose executable lives under this root are considered. */
    root?: string;
    /** Case-insensitive image-name matches (with or without .exe). */
    imageNames?: string[];
    /** Consider processes created at/after this ms epoch (launch time minus slack). */
    sinceMs: number;
    /** Ignore the MO2 organizer itself when it happens to match. */
    excludePids?: number[];
    timeoutMs?: number;
}
export declare function findStartedProcesses(options: FindStartedOptions): Promise<LaunchEvidence>;
/** Split a Windows command line into argv, honouring double quotes. */
export declare function splitArguments(commandLine: string): string[];
export {};

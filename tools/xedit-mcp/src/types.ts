export const MCP_ERROR_CODES = {
  INVALID_REQUEST: "invalid_request",
  READONLY_POLICY_DENIED: "readonly_policy_denied",
  INVALID_ARGUMENTS: "invalid_arguments",
  STATE_VIOLATION: "state_violation",
  DAEMON_ERROR: "daemon_error",
  INTERNAL_ERROR: "internal_error",
  MCP_MODE_REQUIRED: "mcp_mode_required",
  SNAPSHOT_FAILED: "snapshot_failed",
  CONFIRM_REQUIRED: "confirm_required",
  CONFIRM_TOKEN_INVALID: "confirm_token_invalid",
  CONFIRM_TOKEN_EXPIRED: "confirm_token_expired",
  UNSUPPORTED_BY_DAEMON: "unsupported_by_daemon",
  MUTATION_REQUIRES_IKNOWWHATIMDOING: "mutation_requires_iknowwhatimdoing",
  CONSENT_REQUIRED: "consent_required",
  STATE_CONFLICT: "state_conflict",
  DIRTY_STATE_UNAVAILABLE: "dirty_state_unavailable",
} as const;

export type McpErrorCode =
  | (typeof MCP_ERROR_CODES)[keyof typeof MCP_ERROR_CODES]
  | `rule_${string}`;

export type Severity = "MEDIUM" | "HIGH" | "CRITICAL";

export interface Warning {
  code: string;
  message: string;
  severity: "MEDIUM" | "HIGH";
}

export interface ChangedSet {
  files: string[];
  records: string[];
  counts: { added: number; modified: number; deleted: number };
}

export type EnvelopeStatus =
  | "completed"
  | "pending_shutdown"
  | "partial"
  | "preview"
  | "refused";

export interface EnvelopeBase {
  tool: string;
  summary: string;
  warnings: Warning[];
}

export interface PoseEpoch {
  daemonPid: number;
  readySince: number;
  launchGeneration: number;
}

export interface PoseCorrelation extends PoseEpoch {
  schema: "xedit-pose-correlation/v1";
  requestId: string;
  responseRequestId: string;
  command: "records.pose_snapshot";
  requestProjectionSha256: string;
  resultProjectionSha256: string;
}

export interface EnvelopeOk extends EnvelopeBase {
  /** Only a successful, correlated atomic pose reply carries this metadata. */
  nativeCorrelation?: PoseCorrelation;
  ok: true;
  data?: unknown;
  changed?: ChangedSet;
  status?: Exclude<EnvelopeStatus, "refused">;
  snapshotId?: string;
  dirty?: { files: string[]; unsavedChangeCount: number };
  readback?: { kind: "snapshot" | "resource"; ref: string };
  preview?: { from: unknown; to: unknown; affected: unknown[] };
  confirmToken?: string;
  expiresAt?: string;
}

export interface EnvelopeRefusal extends EnvelopeBase {
  ok: false;
  code: McpErrorCode;
  status?: "refused";
  severity?: Severity;
  hint?: string;
  rationale?: string;
  matched?: Record<string, unknown>;
  detail?: Record<string, unknown>;
}

export type Envelope = EnvelopeOk | EnvelopeRefusal;

export interface Finding {
  ruleId: string;
  matched: Record<string, unknown>;
  message: string;
}

export interface ToolContext {
  daemonPid?: number;
  loadOrder?: string[];
  /** Plugins this session created in memory; they are read-only until saved. */
  createdFiles?: string[];
  consentEnabled?: boolean;
  mcpModeActive?: boolean;
  capabilities?: CapabilitiesSnapshot;
  /** Session id used for audit + future snapshot pathing. */
  sessionId: string;
}

export interface CapabilitiesSnapshot {
  contractVersion: string;
  gameMode: string;
  commands: string[];
  supports?: Record<string, unknown>;
  /**
   * Whether the daemon built its reference table at startup (native -buildrefs).
   * `undefined` means the daemon's contract does not report it (0.33 and older),
   * which is not the same as `false`.
   */
  referencesBuilt?: boolean | null;
  /** Which field the value came from, so a receipt can name its evidence. */
  referencesSource?: string;
  /** True when the daemon advertises the opt-in reference build at startup. */
  buildRefsOption?: boolean;
  fetchedAt: string;
}

export interface Rule {
  id: string;
  appliesTo: string[];
  riskLevel: Severity;
  description: string;
  suggestion: string;
  rationale?: string;
  check: (input: {
    tool: string;
    args: Record<string, unknown>;
    ctx: ToolContext;
  }) => Finding | null;
}

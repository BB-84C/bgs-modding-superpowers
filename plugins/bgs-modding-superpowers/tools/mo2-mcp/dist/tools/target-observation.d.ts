export declare function classifyTargetObservation(image: string, rows: unknown): {
    readonly status: "unknown";
    readonly reason: "incomplete_process_snapshot";
} | {
    readonly status: "unknown";
    readonly reason: "ambiguous_exact_image";
} | {
    readonly status: "not_found";
    readonly reason: "exact_image_absent_in_this_snapshot";
} | {
    readonly status: "unsupported";
    readonly reason: "same_channel_owner_attestation_not_implemented";
};

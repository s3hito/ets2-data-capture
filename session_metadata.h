#pragma once

#include <functional>
#include <string>
#include <unordered_set>
#include <vector>
#include "capture_writers.h"

namespace ets2dc_capture {

struct SidecarStreams {
	bool has_color = false;
	bool has_depth = false;
	StreamMetadata color;
	StreamMetadata depth;
};

struct SidecarProfile {
	int id = 0;
	SidecarStreams streams;
};

struct SidecarSnapshot {
	std::string name;
	int profile_id = -1;
	std::string color_file;
	std::string depth_file;
	bool has_depth_stats = false;
	DepthStats depth_stats;
};

struct SidecarDocument {
	std::string schema;
	int schema_version = 0;
	std::string writer_revision;
	std::vector<SidecarProfile> profiles;
	std::vector<SidecarSnapshot> snapshots;
};

// Writes a versioned session sidecar before accepted output is written.
// Profiles are grouped by stream layout/source metadata; a source change creates
// a new profile record instead of reusing stale metadata.
class SessionSidecar {
public:
	CaptureResult reset(const std::string& session_directory);
	const std::string& path() const { return file_path_; }
	const std::string& session_directory() const { return session_directory_; }
	bool is_open_for(const std::string& session_directory) const;

	CaptureResult prepareSnapshot(const std::string& snapshot_name,
		const StreamMetadata* color,
		const StreamMetadata* depth,
		const DepthStats* depth_stats,
		const std::string& color_file,
		const std::string& depth_file);

	const std::vector<SidecarProfile>& profiles() const { return profiles_; }
	const std::vector<SidecarSnapshot>& snapshots() const { return snapshots_; }

private:
	std::string session_directory_;
	std::string file_path_;
	std::vector<SidecarProfile> profiles_;
	std::vector<SidecarSnapshot> snapshots_;
	std::unordered_set<std::string> snapshot_names_;
};

CaptureResult loadSessionSidecar(const std::string& sidecar_path, SidecarDocument& out);

// CPU-only snapshot publication helper used by ETS2Hook::saveBuffer(). It
// prepares the sidecar before invoking output save hooks and propagates every
// failed CaptureResult with the failing stage/stream recorded.
struct SnapshotSaveHooks {
	std::function<CaptureResult(const std::string&)> saveColor;
	std::function<CaptureResult(const std::string&)> saveDepth;
};

struct SnapshotWriteReport {
	bool sidecarPrepared = false;
	bool colorWritten = false;
	bool depthWritten = false;
	bool failed = false;
	std::string failedStages; // comma-separated: sidecar,color,depth
	CaptureErrorCode failedCode = CaptureErrorCode::Ok;
	std::string failedMessage;
};

CaptureResult writeSnapshotOutputs(SessionSidecar& sidecar,
	const std::string& session_directory,
	const std::string& base_name,
	const std::string& snapshot_name,
	const StreamMetadata* color,
	const StreamMetadata* depth,
	const DepthStats* depth_stats,
	const SnapshotSaveHooks& hooks,
	SnapshotWriteReport& report);

struct ImportDecision {
	bool apply_reverse_rows = false;
	std::string transform; // none, reverse-rows
	std::string validation_status;
	std::string profile;
};

// Marked output (sidecar present) never receives a second row flip.
// Unmarked legacy recordings require an explicit import profile.
CaptureResult resolveImportProfile(const std::string& sidecar_path,
	const std::string& snapshot_name,
	const std::string& stream,
	const std::string& source_type,
	const std::string& explicit_profile,
	ImportDecision& out);

} // namespace ets2dc_capture

#include "session_metadata.h"

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace ets2dc_capture {

namespace {

CaptureResult MakeOk()
{
	return CaptureResult{ CaptureErrorCode::Ok, std::string() };
}

CaptureResult MakeError(CaptureErrorCode code, const std::string& message)
{
	return CaptureResult{ code, message };
}

std::string JsonEscape(const std::string& value)
{
	std::ostringstream os;
	for (unsigned char c : value) {
		switch (c) {
		case '"': os << "\\\""; break;
		case '\\': os << "\\\\"; break;
		case '\b': os << "\\b"; break;
		case '\f': os << "\\f"; break;
		case '\n': os << "\\n"; break;
		case '\r': os << "\\r"; break;
		case '\t': os << "\\t"; break;
		default:
			if (c < 0x20) {
				os << "\\u" << std::hex << std::setw(4) << std::setfill('0') << static_cast<int>(c) << std::dec;
			}
			else {
				os << static_cast<char>(c);
			}
			break;
		}
	}
	return os.str();
}

std::string JsonString(const std::string& value)
{
	return "\"" + JsonEscape(value) + "\"";
}

std::string JsonNumber(double value)
{
	if (!std::isfinite(value)) return "null";
	std::ostringstream os;
	os << std::setprecision(9) << value;
	return os.str();
}

std::string JsonNumberU64(uint64_t value)
{
	std::ostringstream os;
	os << value;
	return os.str();
}

void WriteStreamFieldsJson(std::ostringstream& os, const StreamMetadata& m,
	const std::string& fieldIndent, const std::string& closeIndent)
{
	os << fieldIndent << "\"source_type\": " << JsonString(m.source_type) << ",\n";
	os << fieldIndent << "\"resource_format\": " << JsonString(m.resource_format) << ",\n";
	os << fieldIndent << "\"view_format\": " << JsonString(m.view_format) << ",\n";
	os << fieldIndent << "\"width\": " << m.width << ",\n";
	os << fieldIndent << "\"height\": " << m.height << ",\n";
	os << fieldIndent << "\"input_pitch\": " << m.input_pitch << ",\n";
	os << fieldIndent << "\"input_orientation\": " << JsonString(m.input_orientation) << ",\n";
	os << fieldIndent << "\"applied_transform\": " << JsonString(m.applied_transform) << ",\n";
	os << fieldIndent << "\"output_origin\": " << JsonString(m.output_origin) << ",\n";
	os << fieldIndent << "\"validation_status\": " << JsonString(m.validation_status) << ",\n";
	os << fieldIndent << "\"orientation_confirmation\": " << JsonString(m.orientation_confirmation) << "\n";
	os << closeIndent << "}";
}

std::string SerializeSnapshotJson(const SidecarSnapshot& s)
{
	std::ostringstream os;
	os << "    {\n";
	os << "      \"name\": " << JsonString(s.name) << ",\n";
	os << "      \"profile_id\": " << s.profile_id;
	if (!s.color_file.empty()) {
		os << ",\n      \"color_file\": " << JsonString(s.color_file);
	}
	if (!s.depth_file.empty()) {
		os << ",\n      \"depth_file\": " << JsonString(s.depth_file);
	}
	if (s.has_depth_stats) {
		os << ",\n      \"depth_stats\": {\n";
		os << "        \"min_value\": " << JsonNumber(s.depth_stats.min_value) << ",\n";
		os << "        \"max_value\": " << JsonNumber(s.depth_stats.max_value) << ",\n";
		os << "        \"finite_samples\": " << JsonNumberU64(s.depth_stats.finite_samples) << ",\n";
		os << "        \"invalid_samples\": " << JsonNumberU64(s.depth_stats.invalid_samples) << ",\n";
		os << "        \"no_finite_samples\": " << (s.depth_stats.no_finite_samples ? "true" : "false") << "\n";
		os << "      }";
	}
	os << "\n    }";
	return os.str();
}

std::string SerializeSidecar(const SidecarDocument& doc)
{
	std::ostringstream os;
	os << "{\n";
	os << "  \"schema\": " << JsonString(doc.schema) << ",\n";
	os << "  \"schema_version\": " << doc.schema_version << ",\n";
	os << "  \"writer_revision\": " << JsonString(doc.writer_revision) << ",\n";
	os << "  \"profiles\": [\n";
	for (size_t i = 0; i < doc.profiles.size(); ++i) {
		const SidecarProfile& p = doc.profiles[i];
		os << "    {\n";
		os << "      \"id\": " << p.id << ",\n";
		os << "      \"streams\": {\n";
		bool first = true;
		if (p.streams.has_color) {
			os << "        \"color\": {\n";
			WriteStreamFieldsJson(os, p.streams.color, "          ", "        ");
			first = false;
		}
		if (p.streams.has_depth) {
			if (!first) os << ",\n";
			os << "        \"depth\": {\n";
			WriteStreamFieldsJson(os, p.streams.depth, "          ", "        ");
		}
		os << "\n      }\n";
		os << "    }" << (i + 1 < doc.profiles.size() ? "," : "") << "\n";
	}
	os << "  ],\n";
	os << "  \"snapshots\": [\n";
	for (size_t i = 0; i < doc.snapshots.size(); ++i) {
		os << SerializeSnapshotJson(doc.snapshots[i]) << (i + 1 < doc.snapshots.size() ? "," : "") << "\n";
	}
	os << "  ]\n";
	os << "}\n";
	return os.str();
}

CaptureResult WriteTextFile(const std::string& path, const std::string& contents)
{
	std::ofstream out(std::filesystem::u8path(path), std::ios::binary | std::ios::trunc);
	if (!out) {
		return MakeError(CaptureErrorCode::MetadataWriteFailed, "cannot open sidecar for writing: " + path);
	}
	out.write(contents.data(), static_cast<std::streamsize>(contents.size()));
	out.flush();
	if (!out.good()) {
		return MakeError(CaptureErrorCode::MetadataWriteFailed, "failed writing sidecar: " + path);
	}
	out.close();
	if (!out.good()) {
		return MakeError(CaptureErrorCode::MetadataWriteFailed, "failed closing sidecar: " + path);
	}
	return MakeOk();
}

CaptureResult AppendSnapshotToFile(const std::string& path, const std::string& snapshotJson)
{
	const std::string tail = "\n  ]\n}\n";
	std::fstream file(std::filesystem::u8path(path), std::ios::binary | std::ios::in | std::ios::out);
	if (!file) {
		return MakeError(CaptureErrorCode::MetadataWriteFailed, "cannot open existing sidecar for append: " + path);
	}
	file.seekg(0, std::ios::end);
	const std::streamoff size = file.tellg();
	if (size < static_cast<std::streamoff>(tail.size())) {
		return MakeError(CaptureErrorCode::MetadataWriteFailed, "existing sidecar is too short to append: " + path);
	}
	file.seekg(size - static_cast<std::streamoff>(tail.size()), std::ios::beg);
	std::string ending(tail.size(), '\0');
	file.read(&ending[0], static_cast<std::streamsize>(tail.size()));
	if (!file || ending != tail) {
		return MakeError(CaptureErrorCode::MetadataWriteFailed, "existing sidecar has unexpected trailing layout: " + path);
	}
	file.clear();
	file.seekp(size - static_cast<std::streamoff>(tail.size()), std::ios::beg);
	const std::string payload = ",\n" + snapshotJson + tail;
	file.write(payload.data(), static_cast<std::streamsize>(payload.size()));
	file.flush();
	bool ok = file.good();
	file.close();
	if (file.fail()) ok = false;
	if (!ok) {
		std::error_code ec;
		std::filesystem::resize_file(std::filesystem::u8path(path), static_cast<std::uintmax_t>(size), ec);
		return MakeError(CaptureErrorCode::MetadataWriteFailed, "failed appending snapshot to sidecar: " + path);
	}
	return MakeOk();
}

bool SameStreamLayout(const StreamMetadata& a, const StreamMetadata& b)
{
	return a.sameProfile(b);
}

// Minimal JSON parser for the sidecar schema written above.
struct JsonValue {
	enum class Type { Null, Bool, Number, String, Array, Object };
	Type type = Type::Null;
	bool boolean = false;
	double number = 0.0;
	std::string string;
	std::vector<JsonValue> array;
	std::vector<std::pair<std::string, JsonValue>> object;

	const JsonValue* Find(const std::string& key) const
	{
		for (const auto& entry : object) {
			if (entry.first == key) return &entry.second;
		}
		return nullptr;
	}
};

class JsonParser {
public:
	explicit JsonParser(const std::string& text) : text_(text) {}

	bool Parse(JsonValue& out, std::string& error)
	{
		SkipWhitespace();
		if (!ParseValue(out)) {
			error = error_.empty() ? "JSON parse error" : error_;
			return false;
		}
		SkipWhitespace();
		if (pos_ != text_.size()) {
			error = "trailing characters in sidecar JSON";
			return false;
		}
		return true;
	}

private:
	const std::string& text_;
	size_t pos_ = 0;
	std::string error_;

	void SkipWhitespace()
	{
		while (pos_ < text_.size()) {
			const char c = text_[pos_];
			if (c == ' ' || c == '\t' || c == '\r' || c == '\n') pos_++;
			else break;
		}
	}

	bool Fail(const std::string& message)
	{
		if (error_.empty()) error_ = message + " at offset " + std::to_string(pos_);
		return false;
	}

	bool Consume(char expected)
	{
		SkipWhitespace();
		if (pos_ >= text_.size() || text_[pos_] != expected) {
			return Fail(std::string("expected '") + expected + "'");
		}
		pos_++;
		return true;
	}

	bool ParseString(std::string& out)
	{
		SkipWhitespace();
		if (pos_ >= text_.size() || text_[pos_] != '"') return Fail("expected string");
		pos_++;
		out.clear();
		while (pos_ < text_.size()) {
			char c = text_[pos_++];
			if (c == '"') return true;
			if (c == '\\') {
				if (pos_ >= text_.size()) return Fail("truncated escape");
				char esc = text_[pos_++];
				switch (esc) {
				case '"': out.push_back('"'); break;
				case '\\': out.push_back('\\'); break;
				case '/': out.push_back('/'); break;
				case 'b': out.push_back('\b'); break;
				case 'f': out.push_back('\f'); break;
				case 'n': out.push_back('\n'); break;
				case 'r': out.push_back('\r'); break;
				case 't': out.push_back('\t'); break;
				case 'u': {
					if (pos_ + 4 > text_.size()) return Fail("truncated unicode escape");
					unsigned code = 0;
					for (int i = 0; i < 4; ++i) {
						char h = text_[pos_++];
						code <<= 4;
						if (h >= '0' && h <= '9') code |= static_cast<unsigned>(h - '0');
						else if (h >= 'a' && h <= 'f') code |= static_cast<unsigned>(h - 'a' + 10);
						else if (h >= 'A' && h <= 'F') code |= static_cast<unsigned>(h - 'A' + 10);
						else return Fail("invalid unicode escape");
					}
					if (code <= 0x7F) out.push_back(static_cast<char>(code));
					else out.push_back('?');
					break;
				}
				default: return Fail("invalid escape"); break;
				}
			}
			else {
				out.push_back(c);
			}
		}
		return Fail("unterminated string");
	}

	bool ParseNumber(JsonValue& out)
	{
		SkipWhitespace();
		const size_t start = pos_;
		if (pos_ < text_.size() && text_[pos_] == '-') pos_++;
		bool digits = false;
		while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') { pos_++; digits = true; }
		if (!digits) return Fail("invalid number");
		if (pos_ < text_.size() && text_[pos_] == '.') {
			pos_++;
			while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') pos_++;
		}
		if (pos_ < text_.size() && (text_[pos_] == 'e' || text_[pos_] == 'E')) {
			pos_++;
			if (pos_ < text_.size() && (text_[pos_] == '+' || text_[pos_] == '-')) pos_++;
			while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') pos_++;
		}
		const std::string token = text_.substr(start, pos_ - start);
		char* end = nullptr;
		out.type = JsonValue::Type::Number;
		out.number = std::strtod(token.c_str(), &end);
		if (end == token.c_str() || *end != '\0') return Fail("invalid number token");
		return true;
	}

	bool ParseValue(JsonValue& out)
	{
		SkipWhitespace();
		if (pos_ >= text_.size()) return Fail("unexpected end of JSON");
		const char c = text_[pos_];
		if (c == '{') {
			pos_++;
			out = JsonValue();
			out.type = JsonValue::Type::Object;
			SkipWhitespace();
			if (pos_ < text_.size() && text_[pos_] == '}') { pos_++; return true; }
			while (true) {
				std::string key;
				if (!ParseString(key)) return false;
				if (!Consume(':')) return false;
				JsonValue value;
				if (!ParseValue(value)) return false;
				out.object.emplace_back(key, std::move(value));
				SkipWhitespace();
				if (pos_ < text_.size() && text_[pos_] == ',') { pos_++; continue; }
				if (!Consume('}')) return false;
				break;
			}
			return true;
		}
		if (c == '[') {
			pos_++;
			out = JsonValue();
			out.type = JsonValue::Type::Array;
			SkipWhitespace();
			if (pos_ < text_.size() && text_[pos_] == ']') { pos_++; return true; }
			while (true) {
				JsonValue value;
				if (!ParseValue(value)) return false;
				out.array.push_back(std::move(value));
				SkipWhitespace();
				if (pos_ < text_.size() && text_[pos_] == ',') { pos_++; continue; }
				if (!Consume(']')) return false;
				break;
			}
			return true;
		}
		if (c == '"') {
			out = JsonValue();
			out.type = JsonValue::Type::String;
			return ParseString(out.string);
		}
		if (text_.compare(pos_, 4, "true") == 0) {
			pos_ += 4; out = JsonValue(); out.type = JsonValue::Type::Bool; out.boolean = true; return true;
		}
		if (text_.compare(pos_, 5, "false") == 0) {
			pos_ += 5; out = JsonValue(); out.type = JsonValue::Type::Bool; out.boolean = false; return true;
		}
		if (text_.compare(pos_, 4, "null") == 0) {
			pos_ += 4; out = JsonValue(); out.type = JsonValue::Type::Null; return true;
		}
		if (c == '-' || (c >= '0' && c <= '9')) return ParseNumber(out);
		return Fail("unexpected token");
	}
};

bool GetString(const JsonValue& obj, const std::string& key, std::string& out)
{
	const JsonValue* v = obj.Find(key);
	if (!v || v->type != JsonValue::Type::String) return false;
	out = v->string;
	return true;
}

bool GetNumber(const JsonValue& obj, const std::string& key, double& out)
{
	const JsonValue* v = obj.Find(key);
	if (!v || v->type != JsonValue::Type::Number) return false;
	out = v->number;
	return true;
}

bool GetBool(const JsonValue& obj, const std::string& key, bool& out)
{
	const JsonValue* v = obj.Find(key);
	if (!v || v->type != JsonValue::Type::Bool) return false;
	out = v->boolean;
	return true;
}

bool ParseStreamJson(const JsonValue& obj, StreamMetadata& out, std::string& error)
{
	if (obj.type != JsonValue::Type::Object) {
		error = "stream entry is not an object";
		return false;
	}
	double width = 0, height = 0, pitch = 0;
	if (!GetString(obj, "source_type", out.source_type)
		|| !GetString(obj, "resource_format", out.resource_format)
		|| !GetString(obj, "view_format", out.view_format)
		|| !GetNumber(obj, "width", width) || !GetNumber(obj, "height", height)
		|| !GetNumber(obj, "input_pitch", pitch)
		|| !GetString(obj, "input_orientation", out.input_orientation)
		|| !GetString(obj, "applied_transform", out.applied_transform)
		|| !GetString(obj, "output_origin", out.output_origin)
		|| !GetString(obj, "validation_status", out.validation_status)
		|| !GetString(obj, "orientation_confirmation", out.orientation_confirmation)) {
		error = "stream metadata missing required field";
		return false;
	}
	if (width < 0 || height < 0 || pitch < 0 || width > 4294967295.0 || height > 4294967295.0) {
		error = "stream metadata numeric field out of range";
		return false;
	}
	out.width = static_cast<uint32_t>(width);
	out.height = static_cast<uint32_t>(height);
	out.input_pitch = static_cast<size_t>(pitch);
	return true;
}

bool ParseDepthStatsJson(const JsonValue& obj, DepthStats& out, std::string& error)
{
	if (obj.type != JsonValue::Type::Object) {
		error = "depth_stats is not an object";
		return false;
	}
	double minValue = 0, maxValue = 0, finite = 0, invalid = 0;
	bool noFinite = false;
	if (!GetNumber(obj, "min_value", minValue) || !GetNumber(obj, "max_value", maxValue)
		|| !GetNumber(obj, "finite_samples", finite) || !GetNumber(obj, "invalid_samples", invalid)
		|| !GetBool(obj, "no_finite_samples", noFinite)) {
		error = "depth_stats missing required field";
		return false;
	}
	out.min_value = minValue;
	out.max_value = maxValue;
	out.finite_samples = static_cast<uint64_t>(finite);
	out.invalid_samples = static_cast<uint64_t>(invalid);
	out.no_finite_samples = noFinite;
	return true;
}

} // namespace

bool SessionSidecar::is_open_for(const std::string& session_directory) const
{
	return !session_directory_.empty() && session_directory_ == session_directory;
}

CaptureResult SessionSidecar::reset(const std::string& session_directory)
{
	if (session_directory.empty()) {
		return MakeError(CaptureErrorCode::InvalidData, "session directory is empty");
	}
	std::filesystem::path dir = std::filesystem::u8path(session_directory);
	const std::string newPath = (dir / kSessionSidecarFileName).u8string();
	if (std::filesystem::exists(std::filesystem::u8path(newPath))) {
		if (!std::filesystem::is_regular_file(std::filesystem::u8path(newPath))) {
			return MakeError(CaptureErrorCode::MetadataReadFailed,
				"existing sidecar path is not a regular file: " + newPath);
		}
		SidecarDocument existing;
		CaptureResult loaded = loadSessionSidecar(newPath, existing);
		if (!loaded.ok()) {
			return loaded;
		}
		if (existing.writer_revision != kWriterRevision) {
			return MakeError(CaptureErrorCode::InvalidSidecar,
				"existing sidecar writer_revision '" + existing.writer_revision
				+ "' is incompatible with '" + kWriterRevision + "': " + newPath);
		}
		session_directory_ = session_directory;
		file_path_ = newPath;
		profiles_ = std::move(existing.profiles);
		snapshots_ = std::move(existing.snapshots);
		snapshot_names_.clear();
		for (const SidecarSnapshot& snapshot : snapshots_) {
			snapshot_names_.insert(snapshot.name);
		}
		return MakeOk();
	}
	session_directory_ = session_directory;
	file_path_ = newPath;
	profiles_.clear();
	snapshots_.clear();
	snapshot_names_.clear();
	return MakeOk();
}

CaptureResult SessionSidecar::prepareSnapshot(const std::string& snapshot_name,
	const StreamMetadata* color,
	const StreamMetadata* depth,
	const DepthStats* depth_stats,
	const std::string& color_file,
	const std::string& depth_file)
{
	if (file_path_.empty()) {
		return MakeError(CaptureErrorCode::MetadataWriteFailed, "session sidecar path is not initialized");
	}
	if (color == nullptr && depth == nullptr) {
		return MakeError(CaptureErrorCode::InvalidData, "snapshot has no output streams");
	}
	if (snapshot_name.empty()) {
		return MakeError(CaptureErrorCode::InvalidData, "snapshot name is empty");
	}
	if (snapshot_names_.count(snapshot_name) != 0) {
		return MakeError(CaptureErrorCode::DuplicateSnapshotId,
			"duplicate snapshot identifier in session sidecar: " + snapshot_name);
	}

	int profileId = -1;
	for (const SidecarProfile& p : profiles_) {
		const bool colorMatch = (color == nullptr) ? !p.streams.has_color
			: (p.streams.has_color && SameStreamLayout(p.streams.color, *color));
		const bool depthMatch = (depth == nullptr) ? !p.streams.has_depth
			: (p.streams.has_depth && SameStreamLayout(p.streams.depth, *depth));
		if (colorMatch && depthMatch) {
			profileId = p.id;
			break;
		}
	}

	const bool newProfile = (profileId < 0);
	if (newProfile) {
		profileId = profiles_.empty() ? 0 : (profiles_.back().id + 1);
		for (const SidecarProfile& p : profiles_) {
			if (p.id >= profileId) profileId = p.id + 1;
		}
	}

	SidecarSnapshot snapshot;
	snapshot.name = snapshot_name;
	snapshot.profile_id = profileId;
	if (color != nullptr) snapshot.color_file = color_file;
	if (depth != nullptr) {
		snapshot.depth_file = depth_file;
		if (depth_stats != nullptr) {
			snapshot.has_depth_stats = true;
			snapshot.depth_stats = *depth_stats;
		}
	}

	if (!newProfile && !snapshots_.empty()) {
		// Common path: append only the new snapshot object in O(1) bytes without
		// copying or reserializing prior profiles/snapshots.
		CaptureResult append = AppendSnapshotToFile(file_path_, SerializeSnapshotJson(snapshot));
		if (!append.ok()) return append;
		snapshots_.push_back(snapshot);
		snapshot_names_.insert(snapshot_name);
		return MakeOk();
	}

	std::vector<SidecarProfile> profiles = profiles_;
	if (newProfile) {
		SidecarProfile profile;
		profile.id = profileId;
		if (color != nullptr) {
			profile.streams.has_color = true;
			profile.streams.color = *color;
		}
		if (depth != nullptr) {
			profile.streams.has_depth = true;
			profile.streams.depth = *depth;
		}
		profiles.push_back(profile);
	}
	std::vector<SidecarSnapshot> snapshots = snapshots_;
	snapshots.push_back(snapshot);

	SidecarDocument doc;
	doc.schema = kSessionSidecarSchema;
	doc.schema_version = kSessionSidecarSchemaVersion;
	doc.writer_revision = kWriterRevision;
	doc.profiles = profiles;
	doc.snapshots = snapshots;
	CaptureResult write = WriteTextFile(file_path_, SerializeSidecar(doc));
	if (!write.ok()) return write;

	profiles_.swap(profiles);
	snapshots_.swap(snapshots);
	snapshot_names_.insert(snapshot_name);
	return MakeOk();
}

CaptureResult writeSnapshotOutputs(SessionSidecar& sidecar,
	const std::string& session_directory,
	const std::string& base_name,
	const std::string& snapshot_name,
	const StreamMetadata* color,
	const StreamMetadata* depth,
	const DepthStats* depth_stats,
	const SnapshotSaveHooks& hooks,
	SnapshotWriteReport& report)
{
	report = SnapshotWriteReport();
	if (color == nullptr && depth == nullptr) {
		report.failed = true;
		report.failedStages = "metadata";
		report.failedCode = CaptureErrorCode::InvalidData;
		report.failedMessage = "snapshot has no output streams";
		return MakeError(report.failedCode, report.failedMessage);
	}
	if (color != nullptr && !hooks.saveColor) {
		report.failed = true;
		report.failedStages = "color";
		report.failedCode = CaptureErrorCode::InvalidData;
		report.failedMessage = "missing color save hook";
		return MakeError(report.failedCode, report.failedMessage);
	}
	if (depth != nullptr && !hooks.saveDepth) {
		report.failed = true;
		report.failedStages = "depth";
		report.failedCode = CaptureErrorCode::InvalidData;
		report.failedMessage = "missing depth save hook";
		return MakeError(report.failedCode, report.failedMessage);
	}

	if (!sidecar.is_open_for(session_directory)) {
		CaptureResult reset = sidecar.reset(session_directory);
		if (!reset.ok()) {
			report.failed = true;
			report.failedStages = "sidecar";
			report.failedCode = reset.code;
			report.failedMessage = reset.message;
			return reset;
		}
	}

	const std::string colorFile = color != nullptr ? (snapshot_name + ".bmp") : std::string();
	const std::string depthFile = depth != nullptr ? (snapshot_name + ".depth.raw") : std::string();
	CaptureResult sidecarResult = sidecar.prepareSnapshot(snapshot_name, color, depth, depth_stats,
		colorFile, depthFile);
	if (!sidecarResult.ok()) {
		report.failed = true;
		report.failedStages = "sidecar";
		report.failedCode = sidecarResult.code;
		report.failedMessage = sidecarResult.message;
		return sidecarResult;
	}
	report.sidecarPrepared = true;

	CaptureResult firstFailure;
	bool hasFailure = false;
	if (color != nullptr) {
		CaptureResult result = hooks.saveColor(base_name);
		if (result.ok()) {
			report.colorWritten = true;
		}
		else {
			if (!hasFailure) {
				firstFailure = result;
				hasFailure = true;
			}
			if (!report.failedStages.empty()) report.failedStages += ",";
			report.failedStages += "color";
		}
	}
	if (depth != nullptr) {
		CaptureResult result = hooks.saveDepth(base_name);
		if (result.ok()) {
			report.depthWritten = true;
		}
		else {
			if (!hasFailure) {
				firstFailure = result;
				hasFailure = true;
			}
			if (!report.failedStages.empty()) report.failedStages += ",";
			report.failedStages += "depth";
		}
	}

	if (hasFailure) {
		report.failed = true;
		report.failedCode = firstFailure.code;
		report.failedMessage = firstFailure.message;
		return firstFailure;
	}
	return MakeOk();
}

CaptureResult loadSessionSidecar(const std::string& sidecar_path, SidecarDocument& out)
{
	out = SidecarDocument();
	std::ifstream in(std::filesystem::u8path(sidecar_path), std::ios::binary);
	if (!in) {
		return MakeError(CaptureErrorCode::MetadataReadFailed, "cannot open sidecar: " + sidecar_path);
	}
	std::ostringstream buffer;
	buffer << in.rdbuf();
	if (!in.good() && !in.eof()) {
		return MakeError(CaptureErrorCode::MetadataReadFailed, "failed reading sidecar: " + sidecar_path);
	}
	const std::string text = buffer.str();

	JsonValue root;
	std::string parseError;
	JsonParser parser(text);
	if (!parser.Parse(root, parseError) || root.type != JsonValue::Type::Object) {
		return MakeError(CaptureErrorCode::InvalidSidecar, "invalid sidecar JSON: " + parseError);
	}

	if (!GetString(root, "schema", out.schema)
		|| !GetString(root, "writer_revision", out.writer_revision)) {
		return MakeError(CaptureErrorCode::InvalidSidecar, "sidecar missing schema or writer_revision");
	}
	double version = 0;
	if (!GetNumber(root, "schema_version", version)) {
		return MakeError(CaptureErrorCode::InvalidSidecar, "sidecar missing schema_version");
	}
	out.schema_version = static_cast<int>(version);
	if (out.schema != kSessionSidecarSchema || out.schema_version != kSessionSidecarSchemaVersion) {
		return MakeError(CaptureErrorCode::InvalidSidecar,
			"unsupported sidecar schema/version: " + out.schema + " v" + std::to_string(out.schema_version));
	}

	const JsonValue* profilesValue = root.Find("profiles");
	const JsonValue* snapshotsValue = root.Find("snapshots");
	if (!profilesValue || profilesValue->type != JsonValue::Type::Array
		|| !snapshotsValue || snapshotsValue->type != JsonValue::Type::Array) {
		return MakeError(CaptureErrorCode::InvalidSidecar, "sidecar missing profiles/snapshots arrays");
	}

	std::unordered_set<int> profileIds;
	for (const JsonValue& pv : profilesValue->array) {
		if (pv.type != JsonValue::Type::Object) {
			return MakeError(CaptureErrorCode::InvalidSidecar, "profile entry is not an object");
		}
		double id = 0;
		if (!GetNumber(pv, "id", id) || id < 0 || id > 2147483647.0) {
			return MakeError(CaptureErrorCode::InvalidSidecar, "profile missing/invalid id");
		}
		SidecarProfile profile;
		profile.id = static_cast<int>(id);
		if (!profileIds.insert(profile.id).second) {
			return MakeError(CaptureErrorCode::InvalidSidecar,
				"duplicate profile id in sidecar: " + std::to_string(profile.id));
		}
		const JsonValue* streams = pv.Find("streams");
		if (!streams || streams->type != JsonValue::Type::Object) {
			return MakeError(CaptureErrorCode::InvalidSidecar, "profile missing streams object");
		}
		std::string streamError;
		if (const JsonValue* color = streams->Find("color")) {
			if (!ParseStreamJson(*color, profile.streams.color, streamError)) {
				return MakeError(CaptureErrorCode::InvalidSidecar, "color stream: " + streamError);
			}
			profile.streams.color.stream = "color";
			profile.streams.has_color = true;
		}
		if (const JsonValue* depth = streams->Find("depth")) {
			if (!ParseStreamJson(*depth, profile.streams.depth, streamError)) {
				return MakeError(CaptureErrorCode::InvalidSidecar, "depth stream: " + streamError);
			}
			profile.streams.depth.stream = "depth";
			profile.streams.has_depth = true;
		}
		if (!profile.streams.has_color && !profile.streams.has_depth) {
			return MakeError(CaptureErrorCode::InvalidSidecar, "profile has no streams");
		}
		out.profiles.push_back(profile);
	}

	std::unordered_set<std::string> snapshotNames;
	for (const JsonValue& sv : snapshotsValue->array) {
		if (sv.type != JsonValue::Type::Object) {
			return MakeError(CaptureErrorCode::InvalidSidecar, "snapshot entry is not an object");
		}
		SidecarSnapshot snapshot;
		double profileId = 0;
		if (!GetString(sv, "name", snapshot.name) || snapshot.name.empty()
			|| !GetNumber(sv, "profile_id", profileId) || profileId < 0 || profileId > 2147483647.0) {
			return MakeError(CaptureErrorCode::InvalidSidecar, "snapshot missing/invalid name/profile_id");
		}
		snapshot.profile_id = static_cast<int>(profileId);
		if (!snapshotNames.insert(snapshot.name).second) {
			return MakeError(CaptureErrorCode::InvalidSidecar,
				"duplicate snapshot identifier in sidecar: " + snapshot.name);
		}
		if (profileIds.count(snapshot.profile_id) == 0) {
			return MakeError(CaptureErrorCode::InvalidSidecar,
				"snapshot references missing profile id " + std::to_string(snapshot.profile_id));
		}
		GetString(sv, "color_file", snapshot.color_file);
		GetString(sv, "depth_file", snapshot.depth_file);
		if (const JsonValue* stats = sv.Find("depth_stats")) {
			std::string statsError;
			if (!ParseDepthStatsJson(*stats, snapshot.depth_stats, statsError)) {
				return MakeError(CaptureErrorCode::InvalidSidecar, statsError);
			}
			snapshot.has_depth_stats = true;
		}
		out.snapshots.push_back(snapshot);
	}
	return MakeOk();
}

CaptureResult resolveImportProfile(const std::string& sidecar_path,
	const std::string& snapshot_name,
	const std::string& stream,
	const std::string& source_type,
	const std::string& explicit_profile,
	ImportDecision& out)
{
	out = ImportDecision();
	const bool hasSidecar = std::filesystem::exists(std::filesystem::u8path(sidecar_path));

	if (hasSidecar) {
		SidecarDocument doc;
		CaptureResult load = loadSessionSidecar(sidecar_path, doc);
		if (!load.ok()) return load;

		const SidecarSnapshot* snapshot = nullptr;
		for (const SidecarSnapshot& s : doc.snapshots) {
			if (s.name == snapshot_name) {
				snapshot = &s;
				break;
			}
		}
		if (snapshot == nullptr) {
			return MakeError(CaptureErrorCode::SnapshotNotInSidecar,
				"snapshot not found in sidecar: " + snapshot_name);
		}
		const SidecarProfile* profile = nullptr;
		for (const SidecarProfile& p : doc.profiles) {
			if (p.id == snapshot->profile_id) {
				profile = &p;
				break;
			}
		}
		if (profile == nullptr) {
			return MakeError(CaptureErrorCode::InvalidSidecar,
				"snapshot references missing profile id " + std::to_string(snapshot->profile_id));
		}
		const StreamMetadata* metadata = nullptr;
		if (stream == "color" && profile->streams.has_color) metadata = &profile->streams.color;
		if (stream == "depth" && profile->streams.has_depth) metadata = &profile->streams.depth;
		if (metadata == nullptr) {
			return MakeError(CaptureErrorCode::StreamNotInSidecar,
				"stream '" + stream + "' not found for snapshot " + snapshot_name);
		}
		if (!source_type.empty() && source_type != metadata->source_type) {
			return MakeError(CaptureErrorCode::ImportProfileMismatch,
				"marked stream source_type mismatch: sidecar=" + metadata->source_type + " file=" + source_type);
		}
		// Sidecar marks output that already carries the declared transform; never flip again.
		out.apply_reverse_rows = false;
		out.transform = "none";
		out.validation_status = metadata->validation_status;
		out.profile = "marked-sidecar";
		return MakeOk();
	}

	if (explicit_profile.empty()) {
		return MakeError(CaptureErrorCode::ExplicitImportProfileRequired,
			"unmarked recording requires an explicit import profile (legacy-upright or legacy-inverted-dp)");
	}
	if (explicit_profile == "legacy-upright") {
		out.apply_reverse_rows = false;
		out.transform = "none";
		out.validation_status = "verified";
		out.profile = explicit_profile;
		return MakeOk();
	}
	if (explicit_profile == "legacy-inverted-dp") {
		if (stream != "depth" || source_type != "DP") {
			return MakeError(CaptureErrorCode::ImportProfileMismatch,
				"legacy-inverted-dp applies only to DP depth streams (stream=" + stream + ", source_type=" + source_type + ")");
		}
		out.apply_reverse_rows = true;
		out.transform = "reverse-rows";
		out.validation_status = "verified";
		out.profile = explicit_profile;
		return MakeOk();
	}
	return MakeError(CaptureErrorCode::InvalidImportProfile,
		"unknown explicit import profile: " + explicit_profile);
}

} // namespace ets2dc_capture

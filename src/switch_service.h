#pragma once

#include <filesystem>
#include <future>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

enum class SwitchChannelKind
{
	OfficialCn,
	BilibiliCn,
	Global,
	GooglePlay
};

struct SwitchApplyRequest
{
	std::filesystem::path gameExecutablePath;
	std::filesystem::path xxmiLauncherExecutablePath;
	std::filesystem::path modLoaderInstallPath;
	SwitchChannelKind activeChannel = SwitchChannelKind::OfficialCn;
	SwitchChannelKind targetChannel = SwitchChannelKind::OfficialCn;
	int targetChannelIndex = 0;
	int targetProfileIndex = 0;
	std::string activeProfileCode;
	std::string targetProfileCode;
	std::wstring launchArguments;
	bool launchAfterApply = false;
};

struct SwitchCaptureRequest
{
	SwitchChannelKind channel = SwitchChannelKind::OfficialCn;
	std::string profileCode;
};

struct SwitchOperationResult
{
	bool succeeded = false;
	bool launched = false;
	bool usedHardLinks = false;
	bool channelChanged = false;
	bool accountChanged = false;
	bool capturedCurrentAccount = false;
	bool clearedAccountData = false;
	bool updateActiveSelection = false;
	int targetChannelIndex = 0;
	int targetProfileIndex = 0;
	SwitchChannelKind targetChannel = SwitchChannelKind::OfficialCn;
	std::string targetProfileCode;
	long long capturedAtUnix = 0;
	std::string statusMessage;
	std::string errorMessage;
	std::vector<std::string> capturedProfileCodes;
	std::vector<std::string> logEntries;
};

class SwitchService
{
public:
	explicit SwitchService(std::filesystem::path workspaceRoot);
	~SwitchService();

	void Poll();
	bool IsBusy() const;
	std::string GetStatusMessage() const;
	std::optional<SwitchOperationResult> TakeCompletedResult();
	bool QueueApply(SwitchApplyRequest request);
	bool QueueCaptureCurrentAccount(SwitchCaptureRequest request);
	bool HasAccountBackup(SwitchChannelKind channel, std::string_view profileCode) const;
	bool DeleteAccountBackups(std::string_view profileCode);

private:
	SwitchOperationResult ExecuteApply(SwitchApplyRequest request);
	SwitchOperationResult ExecuteCapture(SwitchCaptureRequest request);
	void SetBusyStatus(std::string status);

	mutable std::mutex m_mutex;
	std::future<SwitchOperationResult> m_operationTask;
	bool m_busy = false;
	std::string m_statusMessage;
	std::optional<SwitchOperationResult> m_completedResult;
	std::filesystem::path m_workspaceRoot;
	std::filesystem::path m_switchDataRoot;
};
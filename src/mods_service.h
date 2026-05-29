#pragma once

#include <filesystem>
#include <future>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

enum class ModsDownloadState
{
	Available,
	Downloading,
	Downloaded,
	Failed
};

struct ModsCatalogEntry
{
	int modId = 0;
	int latestFileId = 0;
	std::string name;
	std::string submitterName;
	std::string rootCategoryName;
	std::string leafCategoryName;
	std::string profileUrl;
	std::string previewImageUrl;
	std::string latestFileName;
	std::string latestDownloadUrl;
	std::filesystem::path previewCachePath;
	std::filesystem::path downloadedFilePath;
	long long latestFileSizeBytes = 0;
	long long latestFileDownloadCount = 0;
	long long likeCount = 0;
	long long viewCount = 0;
	long long dateAddedUnix = 0;
	bool isNsfw = false;
	bool previewCached = false;
	ModsDownloadState downloadState = ModsDownloadState::Available;
	std::string downloadError;
};

struct ModsInstalledEntry
{
	int modId = 0;
	int latestFileId = 0;
	std::string name;
	std::string submitterName;
	std::string rootCategoryName;
	std::string leafCategoryName;
	std::string tagLabel;
	std::string versionLabel;
	std::string profileUrl;
	std::string archiveFileName;
	std::filesystem::path archivePath;
	std::filesystem::path currentInstallPath;
	std::filesystem::path installTargetPath;
	long long archiveSizeBytes = 0;
	long long payloadSizeBytes = 0;
	long long downloadedAtUnix = 0;
	long long installedAtUnix = 0;
	long long lastAppliedAtUnix = 0;
	bool archivePresent = false;
	bool enabled = true;
	bool appliedEnabled = true;
	bool hasPendingApply = false;
	bool missingPayload = false;
};

struct ModsCatalogSnapshot
{
	std::vector<ModsCatalogEntry> entries;
	std::vector<ModsInstalledEntry> installedMods;
	std::vector<std::string> workshopFilterKeys;
	std::filesystem::path cacheDirectory;
	std::filesystem::path downloadDirectory;
	std::filesystem::path modLoaderInstallPath;
	std::filesystem::path xxmiLauncherExecutablePath;
	int currentPageIndex = 1;
	int cachedPageCount = 0;
	int knownLastPageIndex = 0;
	bool hasLoaded = false;
	bool isRefreshing = false;
	bool isDownloading = false;
	bool isInstallingModLoader = false;
	bool cacheReady = false;
	bool modLoaderInstalled = false;
	bool hasPendingLoadoutChanges = false;
	int activeDownloadModId = 0;
	size_t previewCachedCount = 0;
	size_t downloadedCount = 0;
	size_t installedModCount = 0;
	size_t enabledInstalledModCount = 0;
	size_t warningInstalledModCount = 0;
	size_t pendingLoadoutChangeCount = 0;
	long long activeInstalledSizeBytes = 0;
	long long totalInstalledSizeBytes = 0;
	float activeDownloadProgress = 0.0f;
	long long activeDownloadReceivedBytes = 0;
	long long activeDownloadTotalBytes = 0;
	float modLoaderInstallProgress = 0.0f;
	long long modLoaderInstallReceivedBytes = 0;
	long long modLoaderInstallTotalBytes = 0;
	std::string statusMessage;
	std::string lastError;
	std::string lastUpdatedLabel;
	std::string modLoaderInstallPathLabel;
	std::string modLoaderVersionLabel;
	std::string modLoaderAssetName;
	std::string modLoaderStatusMessage;
	std::string modLoaderLastError;
};

struct ModsCatalogPageSlice
{
	std::vector<ModsCatalogEntry> entries;
	int pageIndex = 1;
	int pageCount = 1;
	size_t totalMatchCount = 0;
};

class ModsService
{
public:
	explicit ModsService(std::filesystem::path rootCachePath);
	~ModsService();

	void Poll();
	void EnsureRefresh();
	void ForceRefresh();
	void SetActivePage(int pageIndex);
	void SetModLoaderInstallPath(std::filesystem::path installPath);
	void InstallModLoader();
	void RequestDownload(int modId);
	void SetInstalledModEnabled(int modId, bool enabled);
	void ApplyLoadout();
	void RemoveInstalledMod(int modId);
	ModsCatalogSnapshot GetSnapshot() const;
	ModsCatalogPageSlice GetFilteredCatalogPage(std::string_view filterKey, std::string_view query, int pageIndex, size_t pageSize) const;

private:
	void BeginRefreshLocked(int pageIndex);
	bool TryScheduleRefreshLocked(bool forceRequestedPage);
	void LoadModLoaderStateLocked();
	void SaveModLoaderStateLocked() const;
	void RefreshModLoaderInstalledLocked();
	void ReloadInstalledModsLocked();
	void RefreshWorker(int pageIndex);
	void DownloadWorker(int modId);
	void InstallModLoaderWorker(std::filesystem::path installPath);
	void LoadCachedPageLocked(int pageIndex);
	void RecomputeDerivedLocked();

	std::filesystem::path m_rootCachePath;
	std::filesystem::path m_coverCachePath;
	std::filesystem::path m_downloadPath;
	std::filesystem::path m_pageCachePath;
	std::filesystem::path m_modLoaderStatePath;
	mutable std::mutex m_mutex;
	std::future<void> m_refreshTask;
	std::future<void> m_downloadTask;
	std::future<void> m_modLoaderTask;
	int m_requestedPageIndex = 1;
	int m_knownLastPageIndex = 0;
	int m_prefetchCursorPageIndex = 1;
	int m_forcedRefreshPageIndex = 0;
	int m_activeRefreshPageIndex = 0;
	std::unordered_map<int, long long> m_pageCacheTimestamps;
	ModsCatalogSnapshot m_snapshot;
};
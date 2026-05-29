#include "imgui_layer_internal.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <combaseapi.h>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <shellapi.h>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

#include <wincodec.h>

using namespace imgui_layer::detail;

namespace
{
	constexpr ImVec4 kModsCardBackground = ImVec4(10.0f / 255.0f, 10.0f / 255.0f, 10.0f / 255.0f, 1.0f);
	constexpr ImVec4 kModsTechGreen = ImVec4(112.0f / 255.0f, 1.0f, 154.0f / 255.0f, 1.0f);
	constexpr ImVec4 kModsAmber = ImVec4(1.0f, 196.0f / 255.0f, 84.0f / 255.0f, 1.0f);
	constexpr ImVec4 kModsFailureRed = ImVec4(0.88f, 0.22f, 0.18f, 1.0f);
	constexpr float kCardWidthTarget = 320.0f;
	constexpr float kCardImageHeight = 134.0f;
	constexpr float kCardButtonHeight = 32.0f;
	constexpr float kCardFooterInset = 12.0f;
	constexpr size_t kFilteredCatalogPageSize = 24;

	struct WorkshopFilterTag
	{
		std::string label;
		std::string key;
	};

	struct IntegrityRow
	{
		std::string item;
		std::string status;
		ImVec4 statusColor;
	};

	bool PathExists(const std::filesystem::path& path)
	{
		if (path.empty())
		{
			return false;
		}

		std::error_code errorCode;
		return std::filesystem::exists(path, errorCode);
	}

	bool FileExists(const std::filesystem::path& path)
	{
		if (path.empty())
		{
			return false;
		}

		std::error_code errorCode;
		return std::filesystem::is_regular_file(path, errorCode);
	}

	bool DirectoryExists(const std::filesystem::path& path)
	{
		if (path.empty())
		{
			return false;
		}

		std::error_code errorCode;
		return std::filesystem::is_directory(path, errorCode);
	}

	std::filesystem::path ResolveXxmiPackagePath(const std::filesystem::path& launcherExecutablePath)
	{
		if (launcherExecutablePath.empty())
		{
			return {};
		}

		std::error_code errorCode;
		std::filesystem::path currentPath = launcherExecutablePath.parent_path();
		const std::filesystem::path fallbackPath = currentPath / "Resources" / "Packages" / "XXMI";
		while (!currentPath.empty())
		{
			errorCode.clear();
			const std::filesystem::path resourcesPath = currentPath / "Resources";
			if (std::filesystem::is_directory(resourcesPath, errorCode))
			{
				return resourcesPath / "Packages" / "XXMI";
			}

			const std::filesystem::path parentPath = currentPath.parent_path();
			if (parentPath == currentPath)
			{
				break;
			}

			currentPath = parentPath;
		}

		return fallbackPath;
	}

	std::string ToUpperAscii(std::string value)
	{
		for (char& character : value)
		{
			character = static_cast<char>(std::toupper(static_cast<unsigned char>(character)));
		}

		return value;
	}

	std::string CompactLabel(std::string value, size_t maxLength)
	{
		value = ToUpperAscii(std::move(value));
		if (value.size() <= maxLength)
		{
			return value;
		}

		return value.substr(0, maxLength > 3 ? maxLength - 3 : maxLength) + "...";
	}

	std::string FormatCompactNumber(long long value)
	{
		char buffer[32] = {};
		if (value >= 1000000)
		{
			sprintf_s(buffer, "%.1fM", static_cast<double>(value) / 1000000.0);
			return buffer;
		}

		if (value >= 1000)
		{
			sprintf_s(buffer, "%.1fK", static_cast<double>(value) / 1000.0);
			return buffer;
		}

		sprintf_s(buffer, "%lld", value);
		return buffer;
	}

	std::string FormatFileSize(long long bytes)
	{
		char buffer[32] = {};
		const double size = static_cast<double>(bytes);
		if (bytes >= (1024ll * 1024ll * 1024ll))
		{
			sprintf_s(buffer, "%.2f GB", size / (1024.0 * 1024.0 * 1024.0));
			return buffer;
		}

		if (bytes >= (1024ll * 1024ll))
		{
			sprintf_s(buffer, "%.0f MB", size / (1024.0 * 1024.0));
			return buffer;
			return buffer;
		}

		sprintf_s(buffer, "%.0f KB", size / 1024.0);
		return buffer;
	}

	std::string FormatTransferProgressLabel(long long receivedBytes, long long totalBytes)
	{
		if (totalBytes > 0)
		{
			return FormatFileSize(receivedBytes) + " / " + FormatFileSize(totalBytes);
		}

		if (receivedBytes > 0)
		{
			return FormatFileSize(receivedBytes);
		}

		return "PENDING";
	}

	int FormatProgressPercent(float progress)
	{
		return (std::clamp)(static_cast<int>(std::round(progress * 100.0f)), 0, 100);
	}

	float ClampUnit(float value)
	{
		return (std::clamp)(value, 0.0f, 1.0f);
	}

	float EaseOutCubic(float value)
	{
		value = ClampUnit(value);
		const float inverse = 1.0f - value;
		return 1.0f - (inverse * inverse * inverse);
	}

	float ComputeStaggeredRevealProgress(float progress, size_t itemIndex, int columns)
	{
		const int safeColumns = (std::max)(1, columns);
		const float rowIndex = static_cast<float>(itemIndex / static_cast<size_t>(safeColumns));
		const float columnIndex = static_cast<float>(itemIndex % static_cast<size_t>(safeColumns));
		const float delay = (columnIndex * 0.05f) + (rowIndex * 0.03f);
		return ClampUnit((progress - delay) / 0.68f);
	}

	void DrawModsFilterTransitionOverlay(ImDrawList* drawList, const ImVec2& min, const ImVec2& max, float progress, int direction)
	{
		if (drawList == nullptr || max.x <= min.x || max.y <= min.y)
		{
			return;
		}

		const float eased = EaseOutCubic(progress);
		const float blackoutAlpha = (1.0f - eased) * 0.26f;
		const float glowAlpha = (1.0f - progress) * 1.0f;
		const float sweepHalfWidth = (std::max)(72.0f, (max.x - min.x) * 0.18f);
		const float sweepTravel = (max.x - min.x) + (sweepHalfWidth * 2.0f);
		const float sweepCenter = direction >= 0
			? ((min.x - sweepHalfWidth) + (sweepTravel * eased))
			: ((max.x + sweepHalfWidth) - (sweepTravel * eased));

		drawList->PushClipRect(min, max, true);
		if (blackoutAlpha > 0.001f)
		{
			drawList->AddRectFilled(min, max, IM_COL32(5, 5, 5, static_cast<int>(std::round(255.0f * blackoutAlpha))));
		}

		if (glowAlpha > 0.001f)
		{
			const int outerAlpha = static_cast<int>(std::round(108.0f * glowAlpha));
			const int innerAlpha = static_cast<int>(std::round(186.0f * glowAlpha));
			const int edgeAlpha = static_cast<int>(std::round(236.0f * glowAlpha));
			const ImVec2 outerMin = ImVec2(sweepCenter - sweepHalfWidth, min.y);
			const ImVec2 outerMax = ImVec2(sweepCenter + sweepHalfWidth, max.y);
			const ImVec2 innerMin = ImVec2(sweepCenter - (sweepHalfWidth * 0.34f), min.y);
			const ImVec2 innerMax = ImVec2(sweepCenter + (sweepHalfWidth * 0.34f), max.y);
			drawList->AddRectFilledMultiColor(outerMin, outerMax,
				IM_COL32(255, 85, 0, 0),
				IM_COL32(255, 85, 0, outerAlpha),
				IM_COL32(255, 85, 0, outerAlpha),
				IM_COL32(255, 85, 0, 0));
			drawList->AddRectFilledMultiColor(innerMin, innerMax,
				IM_COL32(255, 188, 104, 0),
				IM_COL32(255, 188, 104, innerAlpha),
				IM_COL32(255, 188, 104, innerAlpha),
				IM_COL32(255, 188, 104, 0));
			const float edgeX = direction >= 0
				? sweepCenter + (sweepHalfWidth * 0.16f)
				: sweepCenter - (sweepHalfWidth * 0.16f);
			drawList->AddLine(ImVec2(edgeX, min.y), ImVec2(edgeX, max.y), IM_COL32(255, 240, 214, edgeAlpha), 1.5f);
		}
		drawList->PopClipRect();
	}

	std::string FormatDateLabel(long long unixTimestamp)
	{
		if (unixTimestamp <= 0)
		{
			return "UNKNOWN";
		}

		std::time_t value = static_cast<std::time_t>(unixTimestamp);
		std::tm timeInfo{};
		if (localtime_s(&timeInfo, &value) != 0)
		{
			return "UNKNOWN";
		}

		char buffer[32] = {};
		strftime(buffer, sizeof(buffer), "%Y-%m-%d", &timeInfo);
		return buffer;
	}

	ImVec4 ColorFromModId(int modId)
	{
		switch (modId % 5)
		{
		case 0: return ImVec4(0.96f, 0.68f, 0.20f, 1.0f);
		case 1: return ImVec4(1.0f, 0.85f, 0.42f, 1.0f);
		case 2: return ImVec4(0.97f, 0.78f, 0.30f, 1.0f);
		case 3: return ImVec4(0.92f, 0.66f, 0.20f, 1.0f);
		default: return ImVec4(0.98f, 0.58f, 0.18f, 1.0f);
		}
	}

	template <typename T>
	void SafeRelease(T*& value)
	{
		if (value != nullptr)
		{
			value->Release();
			value = nullptr;
		}
	}

	bool LoadTextureFromWicFile(ID3D11Device* device, const std::filesystem::path& sourcePath, ID3D11Texture2D** outTexture, ID3D11ShaderResourceView** outShaderResourceView, ImVec2* outSize)
	{
		if (device == nullptr || outTexture == nullptr || outShaderResourceView == nullptr || outSize == nullptr)
		{
			return false;
		}

		*outTexture = nullptr;
		*outShaderResourceView = nullptr;
		*outSize = ImVec2(0.0f, 0.0f);

		const HRESULT initResult = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
		const bool shouldUninitialize = SUCCEEDED(initResult);
		if (FAILED(initResult) && initResult != RPC_E_CHANGED_MODE)
		{
			return false;
		}

		IWICImagingFactory* factory = nullptr;
		IWICBitmapDecoder* decoder = nullptr;
		IWICBitmapFrameDecode* frame = nullptr;
		IWICFormatConverter* converter = nullptr;
		ID3D11Texture2D* texture = nullptr;
		ID3D11ShaderResourceView* shaderResourceView = nullptr;
		bool loaded = false;

		if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))
			&& SUCCEEDED(factory->CreateDecoderFromFilename(sourcePath.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &decoder))
			&& SUCCEEDED(decoder->GetFrame(0, &frame))
			&& SUCCEEDED(factory->CreateFormatConverter(&converter)))
		{
			UINT width = 0;
			UINT height = 0;
			if (SUCCEEDED(frame->GetSize(&width, &height))
				&& width > 0
				&& height > 0
				&& SUCCEEDED(converter->Initialize(frame, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom)))
			{
				std::vector<unsigned char> pixels(static_cast<size_t>(width) * static_cast<size_t>(height) * 4u);
				if (SUCCEEDED(converter->CopyPixels(nullptr, width * 4u, static_cast<UINT>(pixels.size()), pixels.data())))
				{
					D3D11_TEXTURE2D_DESC textureDesc{};
					textureDesc.Width = width;
					textureDesc.Height = height;
					textureDesc.MipLevels = 1;
					textureDesc.ArraySize = 1;
					textureDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
					textureDesc.SampleDesc.Count = 1;
					textureDesc.Usage = D3D11_USAGE_DEFAULT;
					textureDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

					D3D11_SUBRESOURCE_DATA subresourceData{};
					subresourceData.pSysMem = pixels.data();
					subresourceData.SysMemPitch = width * 4u;

					D3D11_SHADER_RESOURCE_VIEW_DESC shaderResourceViewDesc{};
					shaderResourceViewDesc.Format = textureDesc.Format;
					shaderResourceViewDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
					shaderResourceViewDesc.Texture2D.MipLevels = 1;

					if (SUCCEEDED(device->CreateTexture2D(&textureDesc, &subresourceData, &texture))
						&& SUCCEEDED(device->CreateShaderResourceView(texture, &shaderResourceViewDesc, &shaderResourceView)))
					{
						*outTexture = texture;
						*outShaderResourceView = shaderResourceView;
						*outSize = ImVec2(static_cast<float>(width), static_cast<float>(height));
						loaded = true;
					}
				}
			}
		}

		if (!loaded)
		{
			SafeRelease(shaderResourceView);
			SafeRelease(texture);
		}

		SafeRelease(converter);
		SafeRelease(frame);
		SafeRelease(decoder);
		SafeRelease(factory);

		if (shouldUninitialize)
		{
			CoUninitialize();
		}

		return loaded;
	}

	std::vector<WorkshopFilterTag> BuildWorkshopFilters(const ModsCatalogSnapshot& snapshot)
	{
		std::vector<WorkshopFilterTag> filters;
		filters.push_back({ "ALL", "" });
		for (const std::string& key : snapshot.workshopFilterKeys)
		{
			filters.push_back({ CompactLabel(key, 16), key });
		}

		return filters;
	}

	void DrawSearchGlyph(ImDrawList* drawList, const ImVec2& center, ImU32 color)
	{
		drawList->AddCircle(center, 4.5f, color, 18, 1.2f);
		drawList->AddLine(ImVec2(center.x + 3.0f, center.y + 3.0f), ImVec2(center.x + 7.0f, center.y + 7.0f), color, 1.2f);
	}

	void DrawImagePlaceholderGlyph(ImDrawList* drawList, const ImVec2& center, ImU32 color)
	{
		const ImVec2 min = ImVec2(center.x - 12.0f, center.y - 9.0f);
		const ImVec2 max = ImVec2(center.x + 12.0f, center.y + 9.0f);
		drawList->AddRect(min, max, color, 0.0f, 0, 1.0f);
		drawList->AddLine(ImVec2(min.x + 2.0f, min.y + 2.0f), ImVec2(max.x - 2.0f, max.y - 2.0f), color, 1.0f);
		drawList->AddLine(ImVec2(max.x - 2.0f, min.y + 2.0f), ImVec2(min.x + 2.0f, max.y - 2.0f), color, 1.0f);
	}

	void DrawCheckGlyph(ImDrawList* drawList, const ImVec2& center, ImU32 color)
	{
		drawList->AddLine(ImVec2(center.x - 5.0f, center.y), ImVec2(center.x - 1.5f, center.y + 4.0f), color, 1.6f);
		drawList->AddLine(ImVec2(center.x - 1.5f, center.y + 4.0f), ImVec2(center.x + 5.5f, center.y - 4.0f), color, 1.6f);
	}

	void DrawDownloadGlyph(ImDrawList* drawList, const ImVec2& center, ImU32 color)
	{
		drawList->AddLine(ImVec2(center.x, center.y - 6.0f), ImVec2(center.x, center.y + 2.0f), color, 1.4f);
		drawList->AddTriangleFilled(ImVec2(center.x - 4.0f, center.y + 1.0f), ImVec2(center.x + 4.0f, center.y + 1.0f), ImVec2(center.x, center.y + 6.0f), color);
		drawList->AddLine(ImVec2(center.x - 6.0f, center.y + 8.0f), ImVec2(center.x + 6.0f, center.y + 8.0f), color, 1.2f);
	}

	void DrawBlurredPreviewImage(ImDrawList* drawList, ImTextureID textureId, const ImVec2& min, const ImVec2& max, const ImVec2& uv0, const ImVec2& uv1)
	{
		if (drawList == nullptr || textureId == 0)
		{
			return;
		}

		const ImVec2 offsets[] = {
			ImVec2(-6.0f, 0.0f),
			ImVec2(6.0f, 0.0f),
			ImVec2(0.0f, -6.0f),
			ImVec2(0.0f, 6.0f),
			ImVec2(-4.0f, 0.0f),
			ImVec2(4.0f, 0.0f),
			ImVec2(0.0f, -4.0f),
			ImVec2(0.0f, 4.0f),
			ImVec2(-4.0f, -4.0f),
			ImVec2(4.0f, -4.0f),
			ImVec2(-4.0f, 4.0f),
			ImVec2(4.0f, 4.0f),
			ImVec2(-2.0f, -2.0f),
			ImVec2(2.0f, -2.0f),
			ImVec2(-2.0f, 2.0f),
			ImVec2(2.0f, 2.0f),
			ImVec2(0.0f, 0.0f)
		};

		drawList->PushClipRect(min, max, true);
		for (const ImVec2& offset : offsets)
		{
			drawList->AddImage(
				textureId,
				ImVec2(min.x + offset.x, min.y + offset.y),
				ImVec2(max.x + offset.x, max.y + offset.y),
				uv0,
				uv1,
				IM_COL32(255, 255, 255, offset.x == 0.0f && offset.y == 0.0f ? 22 : 18));
		}
		drawList->PopClipRect();
		drawList->AddRectFilled(min, max, IM_COL32(0, 0, 0, 176));
		DrawDiagonalLinePattern(drawList, min, max, IM_COL32(34, 34, 34, 192), 12.0f);
		DrawSquareGridPattern(drawList, min, max, IM_COL32(14, 14, 14, 136), 24.0f);
	}

	bool ContainsInsensitive(const std::string& haystack, const char* needle)
	{
		if (needle == nullptr || needle[0] == '\0')
		{
			return true;
		}

		return !haystack.empty() && ImStristr(haystack.c_str(), nullptr, needle, nullptr) != nullptr;
	}

	bool WorkshopCardMatches(const ModsCatalogEntry& card, const std::string& filterKey, const char* query)
	{
		const std::string cardFilterKey = card.rootCategoryName.empty() ? std::string("UNCATEGORIZED") : card.rootCategoryName;
		if (!filterKey.empty() && cardFilterKey != filterKey)
		{
			return false;
		}

		return ContainsInsensitive(card.rootCategoryName, query)
			|| ContainsInsensitive(card.leafCategoryName, query)
			|| ContainsInsensitive(card.submitterName, query)
			|| ContainsInsensitive(card.name, query)
			|| ContainsInsensitive(card.latestFileName, query);
	}

	std::string ClampWrappedText(ImFont* font, float fontSize, const char* text, float wrapWidth, int maxLines)
	{
		if (font == nullptr || text == nullptr || text[0] == '\0' || wrapWidth <= 1.0f || maxLines <= 0)
		{
			return {};
		}

		const char* textEnd = text + std::strlen(text);
		auto skipWhitespace = [&](const char* cursor)
		{
			while (cursor < textEnd && (*cursor == ' ' || *cursor == '\t' || *cursor == '\n' || *cursor == '\r'))
			{
				++cursor;
			}

			return cursor;
		};

		auto trimWhitespace = [](const char* begin, const char* end)
		{
			while (end > begin && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\n' || end[-1] == '\r'))
			{
				--end;
			}

			return end;
		};

		auto advanceUtf8 = [](const char* cursor, const char* end)
		{
			unsigned int codepoint = 0;
			const int consumed = ImTextCharFromUtf8(&codepoint, cursor, end);
			return cursor + (consumed > 0 ? consumed : 1);
		};

		auto isBreakOpportunity = [](unsigned int codepoint)
		{
			switch (codepoint)
			{
			case ' ':
			case '\t':
			case '-':
			case '/':
			case '_':
			case ':':
			case '|':
			case ')':
			case ']':
				return true;
			default:
				return false;
			}
		};

		auto fitLineEnd = [&](const char* lineBegin)
		{
			const char* cursor = lineBegin;
			const char* lastFit = lineBegin;
			const char* lastBreakFit = nullptr;

			while (cursor < textEnd)
			{
				unsigned int codepoint = 0;
				const int consumed = ImTextCharFromUtf8(&codepoint, cursor, textEnd);
				const char* next = cursor + (consumed > 0 ? consumed : 1);
				if (codepoint == '\n' || codepoint == '\r')
				{
					break;
				}

				if (font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, lineBegin, next).x > wrapWidth)
				{
					break;
				}

				lastFit = next;
				if (isBreakOpportunity(codepoint))
				{
					lastBreakFit = next;
				}

				cursor = next;
			}

			if (lastBreakFit != nullptr)
			{
				return trimWhitespace(lineBegin, lastBreakFit);
			}

			if (lastFit == lineBegin)
			{
				return advanceUtf8(lineBegin, textEnd);
			}

			return trimWhitespace(lineBegin, lastFit);
		};

		auto fitLastLine = [&](const char* lineBegin)
		{
			const char* lineEnd = fitLineEnd(lineBegin);
			const char* nextLineBegin = skipWhitespace(lineEnd);
			if (nextLineBegin >= textEnd)
			{
				return std::string(lineBegin, trimWhitespace(lineBegin, lineEnd));
			}

			const char* candidateEnd = trimWhitespace(lineBegin, lineEnd);
			while (candidateEnd > lineBegin)
			{
				std::string candidate(lineBegin, candidateEnd);
				candidate += "...";
				if (font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, candidate.c_str()).x <= wrapWidth)
				{
					return candidate;
				}

				const char* previous = lineBegin;
				for (const char* cursor = lineBegin; cursor < candidateEnd; cursor = advanceUtf8(cursor, candidateEnd))
				{
					previous = cursor;
				}

				candidateEnd = trimWhitespace(lineBegin, previous);
			}

			return std::string("...");
		};

		std::string result;
		const char* textBegin = skipWhitespace(text);
		for (int lineIndex = 0; textBegin < textEnd && lineIndex < maxLines; ++lineIndex)
			{
				if (!result.empty())
				{
					result.push_back('\n');
				}

				if (lineIndex == (maxLines - 1))
				{
					result += fitLastLine(textBegin);
					break;
				}

				const char* lineEnd = fitLineEnd(textBegin);
				result.append(textBegin, trimWhitespace(textBegin, lineEnd));
				textBegin = skipWhitespace(lineEnd);
			}


		return result;
	}

	void ComputeCenteredCropUv(const ImVec2& sourceSize, const ImVec2& targetSize, ImVec2* outUv0, ImVec2* outUv1)
	{
		if (outUv0 == nullptr || outUv1 == nullptr)
		{
			return;
		}

		*outUv0 = ImVec2(0.0f, 0.0f);
		*outUv1 = ImVec2(1.0f, 1.0f);
		if (sourceSize.x <= 0.0f || sourceSize.y <= 0.0f || targetSize.x <= 0.0f || targetSize.y <= 0.0f)
		{
			return;
		}

		const float sourceAspect = sourceSize.x / sourceSize.y;
		const float targetAspect = targetSize.x / targetSize.y;
		if (sourceAspect > targetAspect)
		{
			const float visibleWidth = targetAspect / sourceAspect;
			const float inset = (1.0f - visibleWidth) * 0.5f;
			outUv0->x = inset;
			outUv1->x = 1.0f - inset;
		}
		else if (sourceAspect < targetAspect)
		{
			const float visibleHeight = sourceAspect / targetAspect;
			const float inset = (1.0f - visibleHeight) * 0.5f;
			outUv0->y = inset;
			outUv1->y = 1.0f - inset;
		}
	}
}

void ImGuiLayer::ReleaseModsPreviewTextures()
{
	for (auto& [modId, previewTexture] : m_modsPreviewTextures)
	{
		(void)modId;
		SafeRelease(previewTexture.shaderResourceView);
		SafeRelease(previewTexture.texture);
	}

	m_modsPreviewTextures.clear();
}

ImGuiLayer::ModsPreviewTexture* ImGuiLayer::EnsureModsPreviewTexture(int modId, const std::filesystem::path& sourcePath)
{
	if (m_device == nullptr || sourcePath.empty())
	{
		return nullptr;
	}

	const int currentFrame = ImGui::GetFrameCount();
	if (m_modsPreviewLoadFrame != currentFrame)
	{
		m_modsPreviewLoadFrame = currentFrame;
		m_modsPreviewLoadsThisFrame = 0;
	}

	auto& previewTexture = m_modsPreviewTextures[modId];
	const bool isSameSourcePath = previewTexture.sourcePath == sourcePath;
	if (!isSameSourcePath)
	{
		SafeRelease(previewTexture.shaderResourceView);
		SafeRelease(previewTexture.texture);
		previewTexture.size = ImVec2(0.0f, 0.0f);
		previewTexture.sourcePath = sourcePath;
	}

	if (previewTexture.shaderResourceView != nullptr)
	{
		return &previewTexture;
	}

	if (!std::filesystem::exists(sourcePath))
	{
		return nullptr;
	}

	constexpr int kMaxPreviewLoadsPerFrame = 2;
	if (m_modsPreviewLoadsThisFrame >= kMaxPreviewLoadsPerFrame)
	{
		return nullptr;
	}
	++m_modsPreviewLoadsThisFrame;

	if (!LoadTextureFromWicFile(m_device, sourcePath, &previewTexture.texture, &previewTexture.shaderResourceView, &previewTexture.size))
	{
		return nullptr;
	}

	return &previewTexture;
}

void ImGuiLayer::RenderModsCommunityWorkshopPanel()
{
	if (m_modsService)
	{
		m_modsService->EnsureRefresh();
	}

	const ModsCatalogSnapshot snapshot = m_modsService ? m_modsService->GetSnapshot() : ModsCatalogSnapshot{};
	const int currentPageIndex = (std::max)(1, snapshot.currentPageIndex);

	std::vector<WorkshopFilterTag> filters = BuildWorkshopFilters(snapshot);
	if (filters.empty())
	{
		filters.push_back({ "ALL", "" });
	}

	if (m_modsFilterKey.empty())
	{
		m_modsFilterKey = filters.front().key;
	}
	const auto selectedFilterIt = std::find_if(filters.begin(), filters.end(), [this](const WorkshopFilterTag& filter)
	{
		return filter.key == m_modsFilterKey;
	});
	m_modsFilterIndex = selectedFilterIt == filters.end()
		? 0
		: static_cast<int>(std::distance(filters.begin(), selectedFilterIt));
	if (selectedFilterIt == filters.end())
	{
		m_modsFilterKey = filters.front().key;
	}
	m_modsFilterTransitionProgress = (std::min)(1.0f, m_modsFilterTransitionProgress + (ImGui::GetIO().DeltaTime / 0.34f));

	ImGui::SetNextWindowDockID(m_modsDockId, ImGuiCond_FirstUseEver);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f, 14.0f));
	ImGui::PushStyleColor(ImGuiCol_WindowBg, kConfigPanelBackground);
	ImGui::PushStyleColor(ImGuiCol_Border, kDividerColor);
	constexpr ImGuiWindowFlags panelFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
	if (ImGui::Begin("Community Workshop Grid###mods_workshop_grid", nullptr, panelFlags))
	{
		const float panelWidth = DrawConfigPanelHeader(m_fonts.telemetry, m_fonts.revision, GetLocalizedText("mods.workshop.header", "COMMUNITY WORKSHOP GRID"), "WKSP.01");
		ActivatePanelGrabZone("##ModsWorkshopGrabZone");

		ImDrawList* drawList = ImGui::GetWindowDrawList();
		std::vector<float> filterWidths(filters.size(), 0.0f);
		float totalFilterWidth = 0.0f;
		for (size_t index = 0; index < filters.size(); ++index)
		{
			filterWidths[index] = MeasureTextWidth(m_fonts.revision, kRevisionFontSize, filters[index].label.c_str()) + 20.0f;
			totalFilterWidth += filterWidths[index];
			if (index + 1 < filters.size())
			{
				totalFilterWidth += 6.0f;
			}
		}

		const float syncWidth = 128.0f;
		const float fieldHeight = 34.0f;
		const float rowGap = 10.0f;
		float searchWidth = std::clamp(panelWidth * 0.40f, 220.0f, 420.0f);
		const float oneRowRequiredWidth = searchWidth + 18.0f + totalFilterWidth + 12.0f + syncWidth;
		int toolbarMode = 0;
		if (oneRowRequiredWidth > panelWidth)
		{
			toolbarMode = (panelWidth >= (totalFilterWidth + syncWidth + 12.0f)) ? 1 : 2;
			if (toolbarMode != 0)
			{
				searchWidth = panelWidth;
			}
		}

		bool hasFilteredCatalogView = false;
		ModsCatalogPageSlice filteredPage;

		auto renderSearchField = [&](float width)
		{
			const ImVec2 inputMin = ImGui::GetCursorScreenPos();
			const size_t queryLengthBefore = std::strlen(m_modSearchBuffer.data());
			ImGui::PushFont(m_fonts.telemetry);
			ImGui::PushStyleColor(ImGuiCol_FrameBg, kPureBlack);
			ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, kPureBlack);
			ImGui::PushStyleColor(ImGuiCol_FrameBgActive, kPureBlack);
			ImGui::PushStyleColor(ImGuiCol_Border, kDividerColor);
			ImGui::PushStyleColor(ImGuiCol_Text, kActiveWhite);
			ImGui::PushStyleColor(ImGuiCol_TextDisabled, kSubLabelGray);
			ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
			ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(30.0f, 8.0f));
			ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0.0f);
			ImGui::SetNextItemWidth(width);
			const bool queryChanged = ImGui::InputTextWithHint("##ModsSearchInput", GetLocalizedText("mods.workshop.search_hint", "search live mods..."), m_modSearchBuffer.data(), m_modSearchBuffer.size());
			ImGui::PopStyleVar(3);
			ImGui::PopStyleColor(6);
			ImGui::PopFont();
			DrawSearchGlyph(drawList, ImVec2(inputMin.x + 13.0f, inputMin.y + (fieldHeight * 0.5f)), ToColor(kMutedGray));
			if (queryChanged)
			{
				const size_t queryLengthAfter = std::strlen(m_modSearchBuffer.data());
				m_modsFilterTransitionDirection = queryLengthAfter >= queryLengthBefore ? 1 : -1;
				m_modsFilterTransitionProgress = 0.0f;
				m_modsFilteredPageIndex = 1;
			}
		};

		auto renderSyncButton = [&](const ImVec2& size)
		{
			const char* buttonLabel = snapshot.isRefreshing ? GetLocalizedText("mods.workshop.syncing", "SYNCING") : GetLocalizedText("mods.workshop.sync", "SYNC / RESCAN");
			const ImVec2 buttonMin = ImGui::GetCursorScreenPos();
			const ImVec2 buttonMax = ImVec2(buttonMin.x + size.x, buttonMin.y + size.y);
			ImGui::InvisibleButton("##ModsSyncIndexButton", size);
			const bool hovered = ImGui::IsItemHovered();
			if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
			{
				if (m_modsService)
				{
					m_modsService->ForceRefresh();
				}
			}

			drawList->AddRectFilled(buttonMin, buttonMax, hovered ? ToColor(ImVec4(1.0f, 1.0f, 1.0f, 0.04f)) : 0);
			drawList->AddRect(buttonMin, buttonMax, ToColor(hovered ? kActiveWhite : kDividerColor), 0.0f, 0, 1.0f);
			DrawRefreshGlyph(drawList, ImVec2(buttonMin.x + 14.0f, buttonMin.y + (size.y * 0.5f)), ToColor(hovered ? kActiveWhite : kMutedGray));
			drawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(buttonMin.x + 28.0f, buttonMin.y + 10.0f), ToColor(hovered ? kActiveWhite : kMutedGray), buttonLabel);
		};

		auto renderPageButton = [&](const char* id, const char* label, const ImVec2& size, bool enabled, int currentPageValue, int targetPage)
		{
			const ImVec2 buttonMin = ImGui::GetCursorScreenPos();
			const ImVec2 buttonMax = ImVec2(buttonMin.x + size.x, buttonMin.y + size.y);
			ImGui::InvisibleButton(id, size);
			const bool hovered = enabled && ImGui::IsItemHovered();
			if (enabled && ImGui::IsItemClicked(ImGuiMouseButton_Left))
			{
				m_modsSelectedCard = 0;
				m_modsFilterTransitionDirection = targetPage >= currentPageValue ? 1 : -1;
				m_modsFilterTransitionProgress = 0.0f;
				if (hasFilteredCatalogView)
				{
					m_modsFilteredPageIndex = (std::max)(1, targetPage);
				}
				else if (m_modsService)
				{
					m_modsService->SetActivePage(targetPage);
				}
			}

			const ImVec4 borderColor = enabled ? (hovered ? kActiveWhite : kDividerColor) : WithAlpha(kDividerColor, 0.45f);
			const ImVec4 textColor = enabled ? (hovered ? kActiveWhite : kMutedGray) : WithAlpha(kMutedGray, 0.45f);
			drawList->AddRectFilled(buttonMin, buttonMax, hovered ? ToColor(ImVec4(1.0f, 1.0f, 1.0f, 0.04f)) : 0);
			drawList->AddRect(buttonMin, buttonMax, ToColor(borderColor), 0.0f, 0, 1.0f);
			const float textWidth = MeasureTextWidth(m_fonts.revision, kRevisionFontSize, label);
			drawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(buttonMin.x + ((size.x - textWidth) * 0.5f), buttonMin.y + 8.0f), ToColor(textColor), label);
		};

		auto renderFilterGroup = [&]()
		{
			std::vector<ImRect> chipRects(filters.size());
			const int previousFilterIndex = m_modsFilterIndex;
			constexpr float chipHeight = 28.0f;
			ImGui::PushFont(m_fonts.revision);
			ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6.0f, 0.0f));
			ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, 0.0f));
			ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2(0.5f, 0.5f));
			for (size_t index = 0; index < filters.size(); ++index)
			{
				const bool selected = m_modsFilterKey == filters[index].key;
				const ImVec2 chipMin = ImGui::GetCursorScreenPos();
				ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
				ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(1.0f, 1.0f, 1.0f, 0.04f));
				ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(1.0f, 1.0f, 1.0f, 0.08f));
				ImGui::PushStyleColor(ImGuiCol_Text, selected ? kActiveWhite : kSubLabelGray);
				if (ImGui::Selectable(filters[index].label.c_str(), selected, ImGuiSelectableFlags_DontClosePopups, ImVec2(filterWidths[index], chipHeight)))
				{
					if (!selected)
					{
						m_modsFilterKey = filters[index].key;
						m_modsFilterIndex = static_cast<int>(index);
						m_modsFilteredPageIndex = 1;
						m_modsFilterTransitionProgress = 0.0f;
						m_modsFilterTransitionDirection = static_cast<int>(index) >= previousFilterIndex ? 1 : -1;
					}
				}
				chipRects[index] = ImRect(chipMin, ImVec2(chipMin.x + filterWidths[index], chipMin.y + chipHeight));
				ImGui::PopStyleColor(4);
				if (index + 1 < filters.size())
				{
					ImGui::SameLine();
				}
			}

			if (!chipRects.empty())
			{
				const int highlightIndex = (std::clamp)(m_modsFilterIndex, 0, static_cast<int>(chipRects.size()) - 1);
				const ImRect& targetRect = chipRects[highlightIndex];
				if (!m_modsFilterHighlightReady)
				{
					m_modsFilterHighlightMin = targetRect.Min;
					m_modsFilterHighlightMax = targetRect.Max;
					m_modsFilterHighlightReady = true;
				}
				else
				{
					const float highlightBlend = ClampUnit(ImGui::GetIO().DeltaTime * 15.0f);
					m_modsFilterHighlightMin = ImLerp(m_modsFilterHighlightMin, targetRect.Min, highlightBlend);
					m_modsFilterHighlightMax = ImLerp(m_modsFilterHighlightMax, targetRect.Max, highlightBlend);
				}

				drawList->AddRectFilled(m_modsFilterHighlightMin, m_modsFilterHighlightMax, ToColor(ImVec4(1.0f, 85.0f / 255.0f, 0.0f, 0.09f)));
				drawList->AddRect(m_modsFilterHighlightMin, m_modsFilterHighlightMax, ToColor(WithAlpha(kAccentOrange, 0.92f)), 0.0f, 0, 1.0f);
				drawList->AddRectFilled(
					ImVec2(m_modsFilterHighlightMin.x, m_modsFilterHighlightMax.y - 3.0f),
					m_modsFilterHighlightMax,
					ToColor(kAccentOrange));
				if (m_modsFilterTransitionProgress < 1.0f)
				{
					DrawModsFilterTransitionOverlay(drawList, m_modsFilterHighlightMin, m_modsFilterHighlightMax, m_modsFilterTransitionProgress, m_modsFilterTransitionDirection);
				}
			}
			ImGui::PopStyleVar(3);
			ImGui::PopFont();
		};

		ImGui::PushID("mods_search_filter_bar");
		const ImVec2 toolbarOrigin = ImGui::GetCursorPos();
		ImGui::SetCursorPos(toolbarOrigin);
		renderSearchField(searchWidth);
		if (toolbarMode == 0)
		{
			const float syncX = toolbarOrigin.x + panelWidth - syncWidth;
			const float filterX = (std::max)(toolbarOrigin.x + searchWidth + 18.0f, syncX - 12.0f - totalFilterWidth);
			ImGui::SetCursorPos(ImVec2(filterX, toolbarOrigin.y + 3.0f));
			renderFilterGroup();
			ImGui::SetCursorPos(ImVec2(syncX, toolbarOrigin.y));
			renderSyncButton(ImVec2(syncWidth, fieldHeight));
			ImGui::SetCursorPos(ImVec2(toolbarOrigin.x, toolbarOrigin.y + fieldHeight + 12.0f));
		}
		else if (toolbarMode == 1)
		{
			const float secondRowY = toolbarOrigin.y + fieldHeight + rowGap;
			const float syncX = toolbarOrigin.x + panelWidth - syncWidth;
			const float filterX = (std::max)(toolbarOrigin.x, syncX - 12.0f - totalFilterWidth);
			ImGui::SetCursorPos(ImVec2(filterX, secondRowY + 3.0f));
			renderFilterGroup();
			ImGui::SetCursorPos(ImVec2(syncX, secondRowY));
			renderSyncButton(ImVec2(syncWidth, fieldHeight));
			ImGui::SetCursorPos(ImVec2(toolbarOrigin.x, secondRowY + fieldHeight + 12.0f));
		}
		else
		{
			const float secondRowY = toolbarOrigin.y + fieldHeight + rowGap;
			const float thirdRowY = secondRowY + 28.0f + rowGap;
			ImGui::SetCursorPos(ImVec2(toolbarOrigin.x, secondRowY + 3.0f));
			renderFilterGroup();
			ImGui::SetCursorPos(ImVec2(toolbarOrigin.x + panelWidth - syncWidth, thirdRowY));
			renderSyncButton(ImVec2(syncWidth, fieldHeight));
			ImGui::SetCursorPos(ImVec2(toolbarOrigin.x, thirdRowY + fieldHeight + 12.0f));
		}
		ImGui::PopID();

		hasFilteredCatalogView = m_modSearchBuffer[0] != '\0' || !m_modsFilterKey.empty();
		if (!hasFilteredCatalogView)
		{
			m_modsFilteredPageIndex = 1;
			if (!m_modsFilteredPageCacheKey.empty())
			{
				m_modsFilteredPageCacheKey.clear();
				m_modsFilteredPageCache = ModsCatalogPageSlice{};
			}
		}
		else if (m_modsService)
		{
			const std::string requestedFilteredPageKey = m_modsFilterKey
				+ "|" + m_modSearchBuffer.data()
				+ "|" + std::to_string(m_modsFilteredPageIndex)
				+ "|" + std::to_string(snapshot.cachedPageCount)
				+ "|" + std::to_string(snapshot.currentPageIndex)
				+ "|" + std::to_string(snapshot.entries.size())
				+ "|" + std::to_string(snapshot.activeDownloadModId)
				+ "|" + std::to_string(snapshot.downloadedCount)
				+ "|" + (snapshot.isDownloading ? "1" : "0")
				+ "|" + snapshot.lastUpdatedLabel;
			if (m_modsFilteredPageCacheKey != requestedFilteredPageKey)
			{
				m_modsFilteredPageCache = m_modsService->GetFilteredCatalogPage(m_modsFilterKey, m_modSearchBuffer.data(), m_modsFilteredPageIndex, kFilteredCatalogPageSize);
				m_modsFilteredPageCacheKey = requestedFilteredPageKey;
			}
			filteredPage = m_modsFilteredPageCache;
			m_modsFilteredPageIndex = filteredPage.pageIndex;
		}

		const std::vector<ModsCatalogEntry>& displayEntries = hasFilteredCatalogView ? filteredPage.entries : snapshot.entries;
		const int renderPageToken = hasFilteredCatalogView ? -m_modsFilteredPageIndex : currentPageIndex;
		const std::string renderViewKey = hasFilteredCatalogView
			? (std::string("FILTER|") + m_modsFilterKey + "|" + m_modSearchBuffer.data() + "|" + std::to_string(filteredPage.pageIndex) + "|" + std::to_string(filteredPage.totalMatchCount))
			: (std::string("PAGE|") + std::to_string(currentPageIndex) + "|" + std::to_string(snapshot.entries.size()));
		if (m_modsRenderedPageIndex != renderPageToken || m_modsRenderedViewKey != renderViewKey)
		{
			if (!m_modsRenderedViewKey.empty() && m_modsRenderedViewKey != renderViewKey && m_modsFilterTransitionProgress >= 1.0f)
			{
				m_modsFilterTransitionProgress = 0.0f;
			}
			m_modsRenderedPageIndex = renderPageToken;
			m_modsRenderedViewKey = renderViewKey;
		}
		if (!displayEntries.empty())
		{
			const bool selectedExists = std::any_of(displayEntries.begin(), displayEntries.end(), [this](const ModsCatalogEntry& entry)
			{
				return entry.modId == m_modsSelectedCard;
			});
			if (!selectedExists)
			{
				m_modsSelectedCard = displayEntries.front().modId;
			}
		}

		std::string liveStatus;
		ImVec4 liveStatusColor = kMutedGray;
		if (snapshot.isRefreshing)
		{
			if (snapshot.hasLoaded)
			{
				liveStatus = "PAGE " + std::to_string(currentPageIndex) + " READY // " + CompactLabel(snapshot.statusMessage.empty() ? std::string("SYNCING CURRENT GAMEBANANA PAGE") : snapshot.statusMessage, 56);
			}
			else
			{
				liveStatus = snapshot.statusMessage.empty() ? "SYNCING LIVE GAMEBANANA FEED" : CompactLabel(snapshot.statusMessage, 64);
			}
			liveStatusColor = kModsAmber;
		}
		else if (!snapshot.lastError.empty())
		{
			liveStatus = CompactLabel(snapshot.lastError, 64);
			liveStatusColor = kWarningOrange;
		}
		else if (snapshot.isDownloading)
		{
			liveStatus = snapshot.statusMessage.empty() ? "INSTALLING MOD PACKAGE" : CompactLabel(snapshot.statusMessage, 64);
			liveStatusColor = kModsAmber;
		}
		else if (!snapshot.statusMessage.empty() && (snapshot.statusMessage.find("Install EFMI loader") != std::string::npos || snapshot.statusMessage.find("Another mod install") != std::string::npos))
		{
			liveStatus = CompactLabel(snapshot.statusMessage, 64);
			liveStatusColor = kWarningOrange;
		}
		else if (snapshot.hasLoaded)
		{
			liveStatus = hasFilteredCatalogView
				? ("FILTER PAGE " + std::to_string(filteredPage.pageIndex) + " / " + std::to_string(filteredPage.pageCount) + " // " + std::to_string(filteredPage.totalMatchCount) + " MATCHES")
				: ("PAGE " + std::to_string(currentPageIndex) + " // " + std::to_string(snapshot.entries.size()) + " MODS READY");
			liveStatusColor = kModsTechGreen;
		}
		else
		{
			liveStatus = "AWAITING INITIAL GAMEBANANA SYNC";
		}

		if (!liveStatus.empty())
		{
			ImGui::PushFont(m_fonts.revision);
			ImGui::TextColored(liveStatusColor, "%s", liveStatus.c_str());
			ImGui::PopFont();
			ImGui::Dummy(ImVec2(0.0f, 4.0f));
		}

		const int pagerCurrentPage = hasFilteredCatalogView ? filteredPage.pageIndex : currentPageIndex;
		const bool hasPreviousPage = pagerCurrentPage > 1;
		const bool hasNextPage = hasFilteredCatalogView
			? pagerCurrentPage < filteredPage.pageCount
			: (snapshot.knownLastPageIndex == 0 || currentPageIndex < snapshot.knownLastPageIndex);
		const std::string pageLabel = hasFilteredCatalogView
			? ("FILTER " + std::to_string(filteredPage.pageIndex) + " / " + std::to_string(filteredPage.pageCount))
			: (snapshot.knownLastPageIndex > 0
				? ("PAGE " + std::to_string(currentPageIndex) + " / " + std::to_string(snapshot.knownLastPageIndex))
				: ("PAGE " + std::to_string(currentPageIndex) + " / ?"));
		const std::string cacheLabel = hasFilteredCatalogView
			? (std::to_string(filteredPage.totalMatchCount) + " MATCHES ACROSS " + std::to_string(snapshot.cachedPageCount) + " CACHED PAGES")
			: (std::to_string(snapshot.cachedPageCount) + " PAGES CACHED TO DISK");
		const ImVec2 pagerOrigin = ImGui::GetCursorPos();
		const ImVec2 pagerButtonSize = ImVec2(34.0f, 28.0f);
		ImGui::SetCursorPos(pagerOrigin);
		renderPageButton("##ModsPagePrev", "<", pagerButtonSize, hasPreviousPage, pagerCurrentPage, pagerCurrentPage - 1);
		ImGui::SetCursorPos(ImVec2(pagerOrigin.x + pagerButtonSize.x + 8.0f, pagerOrigin.y + 6.0f));
		const ImVec2 pagerLabelMin = ImGui::GetCursorScreenPos();
		ImGui::PushFont(m_fonts.revision);
		ImGui::TextColored(kActiveWhite, "%s", pageLabel.c_str());
		ImGui::SameLine(0.0f, 12.0f);
		ImGui::TextColored(kMutedGray, "%s", cacheLabel.c_str());
		ImGui::PopFont();
		const ImVec2 pagerLabelMax = ImVec2(pagerLabelMin.x + MeasureTextWidth(m_fonts.revision, kRevisionFontSize, pageLabel.c_str()) + 12.0f + MeasureTextWidth(m_fonts.revision, kRevisionFontSize, cacheLabel.c_str()), pagerLabelMin.y + kRevisionFontSize + 8.0f);
		drawList->AddLine(ImVec2(pagerLabelMin.x, pagerLabelMax.y), ImVec2(pagerLabelMax.x, pagerLabelMax.y), ToColor(WithAlpha(kDividerColor, 0.95f)), 1.0f);
		if (m_modsFilterTransitionProgress < 1.0f)
		{
			DrawModsFilterTransitionOverlay(drawList, ImVec2(pagerLabelMin.x, pagerLabelMax.y - 2.0f), ImVec2(pagerLabelMax.x, pagerLabelMax.y + 3.0f), m_modsFilterTransitionProgress, m_modsFilterTransitionDirection);
		}
		ImGui::SetCursorPos(ImVec2(panelWidth - pagerButtonSize.x, pagerOrigin.y));
		renderPageButton("##ModsPageNext", ">", pagerButtonSize, hasNextPage, pagerCurrentPage, pagerCurrentPage + 1);
		ImGui::Dummy(ImVec2(0.0f, pagerButtonSize.y + 6.0f));

		const float showNsfwLabelWidth = MeasureTextWidth(m_fonts.revision, kRevisionFontSize, "SHOW NSFW");
		ImGui::SetCursorPosX((std::max)(0.0f, panelWidth - showNsfwLabelWidth - 58.0f));
		RenderToggleSwitch("##ModsShowNsfw", &m_modsShowNsfw, ImVec2(36.0f, 18.0f));
		ImGui::SameLine();
		ImGui::PushFont(m_fonts.revision);
		ImGui::TextColored(m_modsShowNsfw ? kAccentOrange : kMutedGray, "%s", GetLocalizedText("mods.workshop.show_nsfw", "SHOW NSFW"));
		ImGui::PopFont();
		ImGui::Dummy(ImVec2(0.0f, 8.0f));

		std::vector<size_t> visibleCards;
		visibleCards.reserve(displayEntries.size());
		for (size_t index = 0; index < displayEntries.size(); ++index)
		{
			visibleCards.push_back(index);
		}

		const float gridHeight = (std::max)(120.0f, ImGui::GetContentRegionAvail().y);
		const float availableWidth = ImGui::GetContentRegionAvail().x;
		const float cardHeight = 356.0f + (std::max)(0.0f, kBrandingFontSize - kBrandingFontSizeBase) * 1.6f;
		const float targetCardWidth = kCardWidthTarget;
		constexpr float cellPaddingX = 10.0f;
		constexpr float cellPaddingY = 10.0f;
		const float cardFootprintWidth = targetCardWidth + (cellPaddingX * 2.0f);
		const int columns = (std::max)(1, static_cast<int>((availableWidth + cellPaddingX) / cardFootprintWidth));
		const float cardWidth = (columns == 1)
			? (std::max)(120.0f, availableWidth - (cellPaddingX * 2.0f))
			: targetCardWidth;

		ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(cellPaddingX, cellPaddingY));
		ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 6.0f);
		ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, ImVec4(1.0f, 85.0f / 255.0f, 0.0f, 0.10f));
		ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, ImVec4(1.0f, 85.0f / 255.0f, 0.0f, 0.76f));
		ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, kAccentOrange);
		ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive, kWarningOrange);

		if (visibleCards.empty())
		{
			const ImVec2 emptyMin = ImGui::GetCursorScreenPos();
			const ImVec2 emptySize = ImVec2(panelWidth, 116.0f);
			const ImVec2 emptyMax = ImVec2(emptyMin.x + emptySize.x, emptyMin.y + emptySize.y);
			drawList->AddRectFilled(emptyMin, emptyMax, ToColor(kModsCardBackground));
			drawList->AddRect(emptyMin, emptyMax, ToColor(kDividerColor), 0.0f, 0, 1.0f);
			const char* emptyHeader = snapshot.isRefreshing ? "SYNCING LIVE MOD INDEX" : (!snapshot.lastError.empty() ? "UNABLE TO LOAD LIVE MODS" : (hasFilteredCatalogView ? "NO CACHED MODS MATCH CURRENT FILTER" : "NO MODULES MATCH CURRENT FILTER"));
			const std::string emptyBody = !snapshot.lastError.empty()
				? CompactLabel(snapshot.lastError, 72)
				: std::string("Adjust the query or switch tag groups to repopulate the live workshop feed.");
			drawList->AddText(m_fonts.telemetry, kTelemetryFontSize, ImVec2(emptyMin.x + 14.0f, emptyMin.y + 18.0f), ToColor(kActiveWhite), emptyHeader);
			drawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(emptyMin.x + 14.0f, emptyMin.y + 44.0f), ToColor(kMutedGray), emptyBody.c_str());
			if (m_modsFilterTransitionProgress < 1.0f)
			{
				DrawModsFilterTransitionOverlay(drawList, emptyMin, emptyMax, m_modsFilterTransitionProgress, m_modsFilterTransitionDirection);
			}
			ImGui::Dummy(emptySize);
		}
		else if (ImGui::BeginTable("ModGridTable", columns, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollY, ImVec2(0.0f, gridHeight)))
		{
			for (int columnIndex = 0; columnIndex < columns; ++columnIndex)
			{
				char columnId[32] = {};
				sprintf_s(columnId, "##ModGridColumn%d", columnIndex);
				ImGui::TableSetupColumn(columnId, ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoResize | ImGuiTableColumnFlags_NoReorder | ImGuiTableColumnFlags_NoSort | ImGuiTableColumnFlags_NoHide, cardWidth);
			}

			ImGui::PushID("mods_card_grid");
			for (size_t visibleIndex = 0; visibleIndex < visibleCards.size(); ++visibleIndex)
			{
				const ModsCatalogEntry& card = displayEntries[visibleCards[visibleIndex]];
				const float stagedProgress = ComputeStaggeredRevealProgress(m_modsFilterTransitionProgress, visibleIndex, columns);
				const float cardReveal = EaseOutCubic(stagedProgress);
				const float cardSlide = 1.0f - cardReveal;
				const float cardOffsetX = static_cast<float>(m_modsFilterTransitionDirection) * (20.0f + (static_cast<float>(visibleIndex % static_cast<size_t>((std::max)(1, columns))) * 6.0f)) * cardSlide;
				ImGui::TableNextColumn();
				const ImVec2 cardCursor = ImGui::GetCursorPos();
				ImGui::SetCursorPos(ImVec2(cardCursor.x + cardOffsetX, cardCursor.y));
				ImGui::PushID(card.modId);
				ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
				ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
				if (ImGui::BeginChild("##ModsWorkshopCard", ImVec2(cardWidth, cardHeight), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
				{
					const ImVec2 cardMin = ImGui::GetWindowPos();
					const ImVec2 cardSize = ImGui::GetWindowSize();
					const ImVec2 cardMax = ImVec2(cardMin.x + cardSize.x, cardMin.y + cardSize.y);
					const float innerPadding = 12.0f;
					const float contentWidth = cardSize.x - (innerPadding * 2.0f);
					const bool selected = m_modsSelectedCard == card.modId;
					ImDrawList* cardDrawList = ImGui::GetWindowDrawList();
					ModsPreviewTexture* previewTexture = EnsureModsPreviewTexture(card.modId, card.previewCachePath);
					const std::string badgeLabel = CompactLabel(card.leafCategoryName.empty() ? card.rootCategoryName : card.leafCategoryName, 18);
					const std::string websiteUrl = card.profileUrl.empty() ? ("https://gamebanana.com/mods/" + std::to_string(card.modId)) : card.profileUrl;
					const std::string authorLabel = "// " + CompactLabel(card.submitterName.empty() ? std::string("GAMEBANANA") : card.submitterName, 24);
					const float titleFontSize = (std::max)(kTelemetryFontSize + 3.0f, kBrandingFontSize * 0.62f);
					const std::string titleLabel = ClampWrappedText(m_fonts.branding, titleFontSize, card.name.c_str(), contentWidth - 6.0f, 2);
					const std::string updatedLabel = "UPDATED " + FormatDateLabel(card.dateAddedUnix);
					const std::string fileMetaLabel = CompactLabel(card.latestFileName.empty() ? std::string("NO FILE") : card.latestFileName, 34);
					const bool loaderReadyForMods = snapshot.modLoaderInstalled && !snapshot.modLoaderInstallPath.empty();
					const bool activeDownloadForCard = snapshot.activeDownloadModId == card.modId && card.downloadState == ModsDownloadState::Downloading;
					const bool downloadBusyElsewhere = snapshot.isDownloading && snapshot.activeDownloadModId != 0 && snapshot.activeDownloadModId != card.modId;
					const int activeDownloadPercent = activeDownloadForCard ? FormatProgressPercent(snapshot.activeDownloadProgress) : 0;
					const std::string transferDetailLabel = activeDownloadForCard
						? FormatTransferProgressLabel(snapshot.activeDownloadReceivedBytes, snapshot.activeDownloadTotalBytes)
						: fileMetaLabel;
					const std::string fallbackPreviewLabel = card.previewCached ? "CACHED PREVIEW" : (card.previewImageUrl.empty() ? "NO PREVIEW" : "REMOTE PREVIEW");
					const bool hideNsfwPreview = card.isNsfw && !m_modsShowNsfw;

					ImGui::SetCursorPos(ImVec2(0.0f, 0.0f));
					ImGui::SetNextItemAllowOverlap();
					ImGui::InvisibleButton("##ModsWorkshopCardHitbox", cardSize);
					const bool cardHovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenOverlappedByItem);
					if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
					{
						m_modsSelectedCard = card.modId;
					}

					cardDrawList->AddRectFilled(cardMin, cardMax, ToColor(kModsCardBackground));
					cardDrawList->AddRect(cardMin, cardMax, ToColor(selected ? kAccentOrange : (cardHovered ? WithAlpha(kAccentOrange, 0.38f) : kDividerColor)), 0.0f, 0, 1.0f);

					const ImVec2 imageMin = ImVec2(cardMin.x + innerPadding, cardMin.y + innerPadding);
					const ImVec2 imageMax = ImVec2(imageMin.x + contentWidth, imageMin.y + kCardImageHeight);
					cardDrawList->AddRectFilled(imageMin, imageMax, IM_COL32(24, 24, 24, 255));
					if (previewTexture != nullptr && previewTexture->shaderResourceView != nullptr)
					{
						ImVec2 imageUv0(0.0f, 0.0f);
						ImVec2 imageUv1(1.0f, 1.0f);
						ComputeCenteredCropUv(previewTexture->size, ImVec2(contentWidth, kCardImageHeight), &imageUv0, &imageUv1);
						if (hideNsfwPreview)
						{
							DrawBlurredPreviewImage(cardDrawList, (ImTextureID)(intptr_t)previewTexture->shaderResourceView, imageMin, imageMax, imageUv0, imageUv1);
						}
						else
						{
							cardDrawList->AddImage((ImTextureID)(intptr_t)previewTexture->shaderResourceView, imageMin, imageMax, imageUv0, imageUv1);
						}
						cardDrawList->AddRectFilled(ImVec2(imageMin.x, imageMax.y - 24.0f), imageMax, IM_COL32(0, 0, 0, 120));
						cardDrawList->AddText(
							m_fonts.revision,
							kRevisionFontSize,
							ImVec2(imageMin.x + 8.0f, imageMax.y - 18.0f),
							ToColor(hideNsfwPreview ? kWarningOrange : (card.isNsfw ? kAccentOrange : kModsTechGreen)),
							hideNsfwPreview ? "NSFW // HIDDEN" : (card.isNsfw ? "NSFW // VISIBLE" : "LIVE PREVIEW"));
						if (hideNsfwPreview)
						{
							const char* previewWarning = "NSFW";
							const float previewWarningWidth = MeasureTextWidth(m_fonts.telemetry, kTelemetryFontSize, previewWarning);
							cardDrawList->AddText(
								m_fonts.telemetry,
								kTelemetryFontSize,
								ImVec2(imageMin.x + ((contentWidth - previewWarningWidth) * 0.5f), imageMin.y + ((kCardImageHeight - kTelemetryFontSize) * 0.5f) - 6.0f),
								ToColor(kActiveWhite),
								previewWarning);
						}
					}
					else
					{
						DrawDiagonalLinePattern(cardDrawList, imageMin, imageMax, IM_COL32(36, 36, 36, 255), 18.0f);
						DrawSquareGridPattern(cardDrawList, imageMin, imageMax, IM_COL32(20, 20, 20, 180), 28.0f);
						DrawImagePlaceholderGlyph(cardDrawList, ImVec2((imageMin.x + imageMax.x) * 0.5f, (imageMin.y + imageMax.y) * 0.5f), ToColor(WithAlpha(kMutedGray, 0.82f)));
						const char* placeholderLabel = hideNsfwPreview ? "NSFW PREVIEW HIDDEN" : fallbackPreviewLabel.c_str();
						const float fallbackWidth = MeasureTextWidth(m_fonts.revision, kRevisionFontSize, placeholderLabel);
						cardDrawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(imageMin.x + ((contentWidth - fallbackWidth) * 0.5f), imageMax.y - 18.0f), ToColor(hideNsfwPreview ? kWarningOrange : (card.previewCached ? kModsTechGreen : kMutedGray)), placeholderLabel);
					}

					const ImVec2 badgeTextSize = m_fonts.revision != nullptr
						? m_fonts.revision->CalcTextSizeA(kRevisionFontSize, FLT_MAX, 0.0f, badgeLabel.c_str())
						: ImGui::CalcTextSize(badgeLabel.c_str());
					const float badgeWidth = badgeTextSize.x + 14.0f;
					const ImVec2 badgeMin = ImVec2(imageMin.x + 8.0f, imageMin.y + 8.0f);
					const ImVec2 badgeMax = ImVec2(badgeMin.x + badgeWidth, badgeMin.y + 18.0f);
					const ImVec2 badgeTextPos = ImVec2(
						std::round(badgeMin.x + ((badgeMax.x - badgeMin.x) - badgeTextSize.x) * 0.5f),
						std::round(badgeMin.y + ((badgeMax.y - badgeMin.y) - badgeTextSize.y) * 0.5f));
					cardDrawList->AddRectFilled(badgeMin, badgeMax, ToColor(kPureBlack));
					cardDrawList->AddRect(badgeMin, badgeMax, ToColor(kDividerColor), 0.0f, 0, 1.0f);
					cardDrawList->AddText(m_fonts.revision, kRevisionFontSize, badgeTextPos, ToColor(ColorFromModId(card.modId)), badgeLabel.c_str());

					const float textStartY = (imageMax.y - cardMin.y) + 12.0f;
					const float authorLocalY = textStartY;
					const float titleLocalY = authorLocalY + kRevisionFontSize + 6.0f;
					const float footerTopY = cardSize.y - kCardButtonHeight - kCardFooterInset;
					const float statusTopY = footerTopY - 28.0f;
					const float statsTopY = statusTopY - 42.0f;
					const float bodyBottomY = statsTopY - 16.0f;
					ImGui::SetCursorPos(ImVec2(innerPadding, authorLocalY));
					ImGui::PushFont(m_fonts.revision);
					ImGui::TextColored(kMutedGray, "%s", authorLabel.c_str());
					ImGui::PopFont();

					float titleHeight = 0.0f;
					const float titleLineAdvance = titleFontSize + 2.0f;
					const char* titleTextBegin = titleLabel.c_str();
					const char* titleTextEnd = titleTextBegin + titleLabel.size();
					const char* titleLineBegin = titleTextBegin;
					int titleLineIndex = 0;
					while (titleLineBegin < titleTextEnd)
					{
						const char* titleLineEnd = titleLineBegin;
						while (titleLineEnd < titleTextEnd && *titleLineEnd != '\n')
						{
							++titleLineEnd;
						}

						if (titleLineEnd > titleLineBegin)
						{
							cardDrawList->AddText(
								m_fonts.branding,
								titleFontSize,
								ImVec2(cardMin.x + innerPadding, cardMin.y + titleLocalY + (titleLineAdvance * static_cast<float>(titleLineIndex))),
								ToColor(kActiveWhite),
								titleLineBegin,
								titleLineEnd);
						}

						titleHeight += titleFontSize;
						++titleLineIndex;
						if (titleLineEnd >= titleTextEnd)
						{
							break;
						}

						titleHeight += 2.0f;
						titleLineBegin = titleLineEnd + 1;
					}
					if (titleHeight <= 0.0f)
					{
						titleHeight = titleFontSize;
					}
					float detailY = titleLocalY + titleHeight + 8.0f;
					ImGui::PushFont(m_fonts.revision);
					if (detailY <= bodyBottomY - (kRevisionFontSize + 4.0f))
					{
						ImGui::SetCursorPos(ImVec2(innerPadding, detailY));
						ImGui::TextColored(kMutedGray, "%s", updatedLabel.c_str());
						detailY += kRevisionFontSize + 4.0f;
					}
					if (detailY <= bodyBottomY - (kRevisionFontSize + 2.0f))
					{
						ImGui::SetCursorPos(ImVec2(innerPadding, detailY));
						ImGui::TextColored(activeDownloadForCard ? kModsAmber : kSubLabelGray, "%s", transferDetailLabel.c_str());
					}
					ImGui::PopFont();
					cardDrawList->AddLine(ImVec2(cardMin.x + innerPadding, cardMin.y + statsTopY - 10.0f), ImVec2(cardMax.x - innerPadding, cardMin.y + statsTopY - 10.0f), ToColor(kDividerColor), 1.0f);

					const std::array<std::pair<std::string, std::string>, 4> stats = { {
						{ "SIZE", FormatFileSize(card.latestFileSizeBytes) },
						{ "DL", FormatCompactNumber(card.latestFileDownloadCount) },
						{ "LIKE", FormatCompactNumber(card.likeCount) },
						{ "VIEW", FormatCompactNumber(card.viewCount) }
					} };
					const float statWidth = contentWidth / 4.0f;
					for (size_t statIndex = 0; statIndex < stats.size(); ++statIndex)
					{
						const float segmentLeft = cardMin.x + innerPadding + (statWidth * static_cast<float>(statIndex));
						if (statIndex > 0)
						{
							cardDrawList->AddLine(ImVec2(segmentLeft, cardMin.y + statsTopY - 2.0f), ImVec2(segmentLeft, cardMin.y + statsTopY + 24.0f), ToColor(WithAlpha(kDividerColor, 0.7f)), 1.0f);
						}
						cardDrawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(segmentLeft + 6.0f, cardMin.y + statsTopY), ToColor(kMutedGray), stats[statIndex].first.c_str());
						cardDrawList->AddText(m_fonts.telemetry, kTelemetryFontSize, ImVec2(segmentLeft + 6.0f, cardMin.y + statsTopY + 12.0f), ToColor(kActiveWhite), stats[statIndex].second.c_str());
					}

					ImVec4 indicatorColor = kSubLabelGray;
					ImVec4 actionFill = kAccentOrange;
					ImVec4 actionBorder = kAccentOrange;
					ImVec4 actionTextColor = kPureBlack;
					std::string statusLabel = "AVAILABLE";
					std::string actionLabel = "INSTALL";
					bool drawCheckIcon = false;
					bool drawRefreshIcon = false;
					bool primaryActionEnabled = true;
					if (card.downloadState == ModsDownloadState::Downloaded)
					{
						indicatorColor = kModsTechGreen;
						actionFill = kPureBlack;
						actionBorder = kModsTechGreen;
						actionTextColor = kModsTechGreen;
						statusLabel = "DOWNLOADED";
						actionLabel = "OPEN MODS";
						drawCheckIcon = true;
					}
					else if (card.downloadState == ModsDownloadState::Downloading)
					{
						const float pulse = 0.55f + (0.45f * (0.5f + (0.5f * std::sin(static_cast<float>(ImGui::GetTime()) * 4.5f))));
						indicatorColor = WithAlpha(kModsAmber, pulse);
						actionFill = kPureBlack;
						actionBorder = kModsAmber;
						actionTextColor = kModsAmber;
						statusLabel = activeDownloadForCard ? ("DOWNLOADING " + std::to_string(activeDownloadPercent) + "%") : std::string("DOWNLOADING");
						actionLabel = activeDownloadForCard ? ("TRANSFER " + std::to_string(activeDownloadPercent) + "%") : std::string("TRANSFER");
						drawRefreshIcon = true;
					}
					else if (downloadBusyElsewhere)
					{
						indicatorColor = WithAlpha(kMutedGray, 0.78f);
						actionFill = kPureBlack;
						actionBorder = WithAlpha(kDividerColor, 0.9f);
						actionTextColor = kMutedGray;
						statusLabel = "TRANSFER BUSY";
						actionLabel = "BUSY";
						primaryActionEnabled = false;
					}
					else if (!loaderReadyForMods)
					{
						indicatorColor = kWarningOrange;
						actionFill = kPureBlack;
						actionBorder = kWarningOrange;
						actionTextColor = kWarningOrange;
						statusLabel = "LOADER REQUIRED";
					}
					else if (card.downloadState == ModsDownloadState::Failed)
					{
						indicatorColor = kModsFailureRed;
						actionFill = kPureBlack;
						actionBorder = kModsFailureRed;
						actionTextColor = kModsFailureRed;
						statusLabel = "FAILED";
						actionLabel = "RETRY";
						drawRefreshIcon = true;
					}

					const ImVec2 statusSquareMin = ImVec2(cardMin.x + innerPadding, cardMin.y + statusTopY);
					const ImVec2 statusSquareMax = ImVec2(statusSquareMin.x + 8.0f, statusSquareMin.y + 8.0f);
					cardDrawList->AddRectFilled(statusSquareMin, statusSquareMax, ToColor(indicatorColor));
					cardDrawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(statusSquareMax.x + 8.0f, statusSquareMin.y - 2.0f), ToColor(indicatorColor), statusLabel.c_str());

					const float websiteWidth = 88.0f;
					const float buttonGap = 8.0f;
					const float mainButtonWidth = contentWidth - websiteWidth - buttonGap;

					ImGui::SetCursorPos(ImVec2(innerPadding, footerTopY));
					ImGui::InvisibleButton("##ModsPrimaryAction", ImVec2(mainButtonWidth, kCardButtonHeight));
					const bool mainHovered = primaryActionEnabled && ImGui::IsItemHovered();
					if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
					{
						m_modsSelectedCard = card.modId;
						if (card.downloadState == ModsDownloadState::Downloaded && !card.downloadedFilePath.empty())
						{
							ShellExecuteW(nullptr, L"open", card.downloadedFilePath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
						}
						else if (primaryActionEnabled && (card.downloadState == ModsDownloadState::Available || card.downloadState == ModsDownloadState::Failed) && m_modsService)
						{
							m_modsService->RequestDownload(card.modId);
						}
					}

					const ImVec2 mainButtonMin = ImGui::GetItemRectMin();
					const ImVec2 mainButtonMax = ImGui::GetItemRectMax();
					cardDrawList->AddRectFilled(mainButtonMin, mainButtonMax, ToColor(mainHovered ? WithAlpha(actionFill, 0.88f) : actionFill));
					if (activeDownloadForCard && snapshot.activeDownloadProgress > 0.0f)
					{
						cardDrawList->AddRectFilled(
							mainButtonMin,
							ImVec2(mainButtonMin.x + ((mainButtonMax.x - mainButtonMin.x) * snapshot.activeDownloadProgress), mainButtonMax.y),
							ToColor(WithAlpha(kModsAmber, 0.16f)));
					}
					cardDrawList->AddRect(mainButtonMin, mainButtonMax, ToColor(actionBorder), 0.0f, 0, 1.0f);
					if (drawCheckIcon)
					{
						DrawCheckGlyph(cardDrawList, ImVec2(mainButtonMin.x + 16.0f, mainButtonMin.y + 16.0f), ToColor(actionTextColor));
					}
					else if (drawRefreshIcon)
					{
						DrawRefreshGlyph(cardDrawList, ImVec2(mainButtonMin.x + 16.0f, mainButtonMin.y + 16.0f), ToColor(actionTextColor));
					}
					else
					{
						DrawDownloadGlyph(cardDrawList, ImVec2(mainButtonMin.x + 16.0f, mainButtonMin.y + 15.0f), ToColor(actionTextColor));
					}
					cardDrawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(mainButtonMin.x + 30.0f, mainButtonMin.y + 10.0f), ToColor(actionTextColor), actionLabel.c_str());

					ImGui::SetCursorPos(ImVec2(innerPadding + mainButtonWidth + buttonGap, footerTopY));
					ImGui::InvisibleButton("##ModsWebsiteButton", ImVec2(websiteWidth, kCardButtonHeight));
					const bool websiteHovered = ImGui::IsItemHovered();
					if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
					{
						ShellExecuteA(nullptr, "open", websiteUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
					}

					const ImVec2 websiteMin = ImGui::GetItemRectMin();
					const ImVec2 websiteMax = ImGui::GetItemRectMax();
					cardDrawList->AddRectFilled(websiteMin, websiteMax, websiteHovered ? ToColor(ImVec4(1.0f, 1.0f, 1.0f, 0.04f)) : 0);
					cardDrawList->AddRect(websiteMin, websiteMax, ToColor(websiteHovered ? kActiveWhite : kDividerColor), 0.0f, 0, 1.0f);
					cardDrawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(websiteMin.x + 18.0f, websiteMin.y + 10.0f), ToColor(websiteHovered ? kActiveWhite : kSubLabelGray), "WEBSITE");
					if (cardReveal < 1.0f)
					{
						DrawModsFilterTransitionOverlay(cardDrawList, cardMin, cardMax, cardReveal, m_modsFilterTransitionDirection);
						cardDrawList->AddRect(cardMin, cardMax, ToColor(WithAlpha(kAccentOrange, 0.30f * (1.0f - cardReveal))), 0.0f, 0, 1.0f);
					}
				}
				ImGui::EndChild();
				ImGui::PopStyleColor();
				ImGui::PopStyleVar();
				ImGui::PopID();
			}
			ImGui::PopID();
			ImGui::EndTable();
		}

		ImGui::PopStyleColor(4);
		ImGui::PopStyleVar(2);
	}
	ImGui::End();
	ImGui::PopStyleColor(2);
	ImGui::PopStyleVar(3);
}

void ImGuiLayer::RenderModsSystemStatusPanel()
{
	const ModsCatalogSnapshot snapshot = m_modsService ? m_modsService->GetSnapshot() : ModsCatalogSnapshot{};
	const bool pathVerified = DoesExecutablePathExist(m_configState.gamePathBuffer.data());
	const std::string gameDirectory = GetDirectoryLabel(m_configState.gamePathBuffer.data());
	const char* gameDirectoryText = gameDirectory.empty() ? "D:\\Games\\Endfield\\" : gameDirectory.c_str();
	const std::string runtimeTitle = snapshot.lastUpdatedLabel.empty() ? std::string("Awaiting initial sync") : snapshot.lastUpdatedLabel;
	const std::string runtimeStatus = !snapshot.lastError.empty() ? std::string("DEGRADED") : (snapshot.isRefreshing ? std::string("SYNCHRONIZING") : std::string("ONLINE"));
	const ImVec4 runtimeColor = !snapshot.lastError.empty() ? kWarningOrange : (snapshot.isRefreshing ? kModsAmber : kLatencyGreen);
	const std::string moduleSummary = std::to_string(snapshot.downloadedCount) + " / " + std::to_string(snapshot.entries.size());
	const std::string moduleLabel = snapshot.entries.empty() ? std::string("EMPTY") : std::string("LOCAL" );
	const std::string pipelineLabel = snapshot.isRefreshing ? std::string("SYNCING") : (!snapshot.lastError.empty() ? std::string("ERROR") : std::string("ONLINE"));
	const ImVec4 pipelineColor = snapshot.isRefreshing ? kModsAmber : (!snapshot.lastError.empty() ? kWarningOrange : kLatencyGreen);

	ImGui::SetNextWindowDockID(m_modsDockId, ImGuiCond_FirstUseEver);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f, 14.0f));
	ImGui::PushStyleColor(ImGuiCol_WindowBg, kConfigPanelBackground);
	ImGui::PushStyleColor(ImGuiCol_Border, kDividerColor);
	constexpr ImGuiWindowFlags panelFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
	if (ImGui::Begin("Modkit // System Status###mods_system_status", nullptr, panelFlags))
	{
		const float panelWidth = DrawConfigPanelHeader(m_fonts.telemetry, m_fonts.revision, GetLocalizedText("mods.system.header", "MODKIT // SYSTEM STATUS"), "DIAG.LIVE");
		ActivatePanelGrabZone("##ModsSystemStatusGrabZone");
		const ImVec2 contentAvail = ImGui::GetContentRegionAvail();
		const float boxSpacing = 10.0f;
		const float boxHeight = (std::clamp)(contentAvail.y * 0.36f, 96.0f, 126.0f);
		const float boxWidth = (std::max)(0.0f, (panelWidth - (boxSpacing * 2.0f)) / 3.0f);

		auto beginStatusBox = [&](const char* id)
		{
			ImGui::PushStyleColor(ImGuiCol_ChildBg, kConfigPanelBackground);
			ImGui::PushStyleColor(ImGuiCol_Border, kDividerColor);
			ImGui::BeginChild(id, ImVec2(boxWidth, boxHeight), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
		};

		auto endStatusBox = [&]()
		{
			ImGui::EndChild();
			ImGui::PopStyleColor(2);
		};

		beginStatusBox("##ModsStatusBoxGamePath");
		{
			ImDrawList* boxDrawList = ImGui::GetWindowDrawList();
			const ImVec2 boxMin = ImGui::GetWindowPos();
			const ImVec2 boxSize = ImGui::GetWindowSize();
			const float textLeft = boxMin.x + 12.0f;
			boxDrawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(textLeft, boxMin.y + 10.0f), ToColor(kMutedGray), "// GAME PATH");
			boxDrawList->AddText(m_fonts.telemetry, kTelemetryFontSize, ImVec2(textLeft, boxMin.y + 32.0f), ToColor(kActiveWhite), gameDirectoryText);
			boxDrawList->AddCircleFilled(ImVec2(textLeft + 3.0f, boxMin.y + boxSize.y - 20.0f), 3.0f, ToColor(pathVerified ? kLatencyGreen : kWarningOrange), 12);
			boxDrawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(textLeft + 12.0f, boxMin.y + boxSize.y - 26.0f), ToColor(pathVerified ? kLatencyGreen : kWarningOrange), pathVerified ? "VERIFIED" : "CHECK TARGET");
			DrawFolderIcon(boxDrawList, ImVec2(boxMin.x + boxSize.x - 28.0f, boxMin.y + 12.0f), ToColor(kMutedGray));
		}
		endStatusBox();

		ImGui::SameLine(0.0f, boxSpacing);

		beginStatusBox("##ModsStatusBoxRuntime");
		{
			ImDrawList* boxDrawList = ImGui::GetWindowDrawList();
			const ImVec2 boxMin = ImGui::GetWindowPos();
			const ImVec2 boxSize = ImGui::GetWindowSize();
			const float textLeft = boxMin.x + 12.0f;
			boxDrawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(textLeft, boxMin.y + 10.0f), ToColor(kMutedGray), "// GAMEBANANA FEED");
			boxDrawList->AddText(m_fonts.telemetry, kTelemetryFontSize, ImVec2(textLeft, boxMin.y + 32.0f), ToColor(kActiveWhite), runtimeTitle.c_str());
			boxDrawList->AddCircleFilled(ImVec2(textLeft + 3.0f, boxMin.y + boxSize.y - 20.0f), 3.0f, ToColor(runtimeColor), 12);
			boxDrawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(textLeft + 12.0f, boxMin.y + boxSize.y - 26.0f), ToColor(runtimeColor), runtimeStatus.c_str());
			DrawChipIcon(boxDrawList, ImVec2(boxMin.x + boxSize.x - 30.0f, boxMin.y + 11.0f), ToColor(kMutedGray));
		}
		endStatusBox();

		ImGui::SameLine(0.0f, boxSpacing);

		beginStatusBox("##ModsStatusBoxModules");
		{
			ImDrawList* boxDrawList = ImGui::GetWindowDrawList();
			const ImVec2 boxMin = ImGui::GetWindowPos();
			const ImVec2 boxSize = ImGui::GetWindowSize();
			const float textLeft = boxMin.x + 12.0f;
			boxDrawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(textLeft, boxMin.y + 10.0f), ToColor(kMutedGray), "// DOWNLOADED MODS");
			const float indexedWidth = MeasureTextWidth(m_fonts.telemetry, 22.0f, moduleSummary.c_str());
			boxDrawList->AddText(m_fonts.telemetry, 22.0f, ImVec2(textLeft, boxMin.y + 28.0f), ToColor(kAccentOrange), moduleSummary.c_str());
			boxDrawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(textLeft + indexedWidth + 8.0f, boxMin.y + 36.0f), ToColor(kActiveWhite), moduleLabel.c_str());
			boxDrawList->AddCircleFilled(ImVec2(textLeft + 3.0f, boxMin.y + boxSize.y - 20.0f), 3.0f, ToColor(snapshot.downloadedCount > 0 ? kAccentOrange : kMutedGray), 12);
			boxDrawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(textLeft + 12.0f, boxMin.y + boxSize.y - 26.0f), ToColor(snapshot.downloadedCount > 0 ? kAccentOrange : kMutedGray), snapshot.downloadedCount > 0 ? "STAGED" : "IDLE");
			DrawPulseIcon(boxDrawList, ImVec2(boxMin.x + boxSize.x - 32.0f, boxMin.y + 10.0f), ToColor(kAccentOrange));
		}
		endStatusBox();

		ImGui::Dummy(ImVec2(0.0f, 12.0f));
		const ImVec2 telemetryRowMin = ImGui::GetCursorScreenPos();
		ImDrawList* statusDrawList = ImGui::GetWindowDrawList();
		const char* telemetryLabel = "GB // PIPELINE";
		const char* checksLabel = "ALL CHECKS";
		const char* passLabel = pipelineLabel.c_str();
		const float telemetryWidth = MeasureTextWidth(m_fonts.revision, kRevisionFontSize, telemetryLabel);
		const float checksWidth = MeasureTextWidth(m_fonts.revision, kRevisionFontSize, checksLabel);
		const float passWidth = MeasureTextWidth(m_fonts.revision, kRevisionFontSize, passLabel);
		const float passX = telemetryRowMin.x + (std::max)(0.0f, panelWidth - passWidth);
		statusDrawList->AddText(m_fonts.revision, kRevisionFontSize, telemetryRowMin, ToColor(kWarningOrange), telemetryLabel);
		const float checksX = passX - 10.0f - checksWidth;
		if (checksX >= telemetryRowMin.x + telemetryWidth + 18.0f)
		{
			statusDrawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(checksX, telemetryRowMin.y), ToColor(kSubLabelGray), checksLabel);
		}
		statusDrawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(passX, telemetryRowMin.y), ToColor(pipelineColor), passLabel);
		ImGui::Dummy(ImVec2(panelWidth, kRevisionFontSize + 8.0f));
		ImGui::PushFont(m_fonts.revision);
		ImGui::TextColored(kMutedGray, "%s", GetLocalizedText("mods.common.loader_target", "MOD LOADER TARGET"));
		ImGui::PopFont();
		ImGui::PushFont(m_fonts.telemetry);
		ImGui::PushTextWrapPos(ImGui::GetCursorPos().x + panelWidth);
		ImGui::TextColored(snapshot.modLoaderInstallPathLabel.empty() ? kSubLabelGray : kActiveWhite, "%s", snapshot.modLoaderInstallPathLabel.empty() ? GetLocalizedText("mods.common.not_configured", "NOT CONFIGURED") : snapshot.modLoaderInstallPathLabel.c_str());
		ImGui::PopTextWrapPos();
		ImGui::PopFont();

		ImGui::Dummy(ImVec2(0.0f, 10.0f));
		ImGui::PushFont(m_fonts.revision);
		ImGui::TextColored(kMutedGray, "%s", GetLocalizedText("mods.common.current_transfer", "CURRENT TRANSFER"));
		ImGui::PopFont();
		ImGui::PushFont(m_fonts.telemetry);
		ImGui::PushTextWrapPos(ImGui::GetCursorPos().x + panelWidth);
		ImGui::TextColored(
			snapshot.isDownloading ? kModsAmber : (snapshot.modLoaderInstalled ? kModsTechGreen : kSubLabelGray),
			"%s",
			snapshot.isDownloading
				? snapshot.statusMessage.c_str()
				: (snapshot.modLoaderStatusMessage.empty() ? "AWAITING MOD INSTALL" : snapshot.modLoaderStatusMessage.c_str()));
		ImGui::PopTextWrapPos();
		ImGui::PopFont();
	}
	ImGui::End();
	ImGui::PopStyleColor(2);
	ImGui::PopStyleVar(3);
}

void ImGuiLayer::RenderModsIntegrityChecklistPanel()
{
	const ModsCatalogSnapshot snapshot = m_modsService ? m_modsService->GetSnapshot() : ModsCatalogSnapshot{};
	const bool pathVerified = DoesExecutablePathExist(m_configState.gamePathBuffer.data());
	const bool modLoaderConfigured = !snapshot.modLoaderInstallPath.empty();
	const bool modLoaderTargetReady = DirectoryExists(snapshot.modLoaderInstallPath);
	const bool efmiMarkerReady = FileExists(snapshot.modLoaderInstallPath / ".endlauncher-efmi.json");
	const bool efmiConfigReady = FileExists(snapshot.modLoaderInstallPath / "d3dx.ini");
	const bool efmiCoreReady = efmiMarkerReady && efmiConfigReady;
	const bool efmiRuntimeReady = FileExists(snapshot.modLoaderInstallPath / "d3d11.dll")
		&& FileExists(snapshot.modLoaderInstallPath / "d3dcompiler_47.dll");
	const bool efmiFoldersReady = DirectoryExists(snapshot.modLoaderInstallPath / "Mods")
		&& DirectoryExists(snapshot.modLoaderInstallPath / "ShaderFixes");
	const bool xxmiLauncherReady = FileExists(snapshot.xxmiLauncherExecutablePath);
	const std::filesystem::path xxmiPackagePath = ResolveXxmiPackagePath(snapshot.xxmiLauncherExecutablePath);
	const bool xxmiPackageReady = FileExists(xxmiPackagePath / "Manifest.json")
		&& FileExists(xxmiPackagePath / "3dmloader.dll")
		&& FileExists(xxmiPackagePath / "d3d11.dll")
		&& FileExists(xxmiPackagePath / "d3dcompiler_47.dll");
	const bool modLaunchChainReady = pathVerified
		&& modLoaderTargetReady
		&& efmiCoreReady
		&& efmiRuntimeReady
		&& efmiFoldersReady
		&& xxmiLauncherReady
		&& xxmiPackageReady;

	ImGui::SetNextWindowDockID(m_modsDockId, ImGuiCond_FirstUseEver);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f, 14.0f));
	ImGui::PushStyleColor(ImGuiCol_WindowBg, kConfigPanelBackground);
	ImGui::PushStyleColor(ImGuiCol_Border, kDividerColor);
	constexpr ImGuiWindowFlags panelFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
	if (ImGui::Begin("Integrity Checklist###mods_integrity_checklist", nullptr, panelFlags))
	{
		const float panelWidth = DrawConfigPanelHeader(m_fonts.telemetry, m_fonts.revision, GetLocalizedText("mods.integrity.header", "INTEGRITY CHECKLIST"), "CHK.ST");
		ActivatePanelGrabZone("##ModsIntegrityGrabZone");
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		const ImVec2 contentMin = ImGui::GetCursorScreenPos();
		const float controlsHeight = 72.0f;
		const float advisoryHeight = 28.0f;
		const float advisorySpacing = 12.0f;
		const float tableHeight = (std::max)(0.0f, ImGui::GetContentRegionAvail().y - controlsHeight - advisoryHeight - (advisorySpacing * 2.0f));

		auto renderChecklistButton = [&](const char* id, const char* label, const ImVec2& size, bool enabled, const ImVec4& accentColor, float progressRatio = 0.0f) -> bool
		{
			const ImVec2 buttonMin = ImGui::GetCursorScreenPos();
			const ImVec2 buttonMax = ImVec2(buttonMin.x + size.x, buttonMin.y + size.y);
			ImGui::InvisibleButton(id, size);
			const bool hovered = enabled && ImGui::IsItemHovered();
			if (progressRatio > 0.0f)
			{
				drawList->AddRectFilled(buttonMin, ImVec2(buttonMin.x + (size.x * progressRatio), buttonMax.y), ToColor(WithAlpha(accentColor, 0.14f)));
			}
			drawList->AddRectFilled(buttonMin, buttonMax, hovered ? ToColor(ImVec4(1.0f, 1.0f, 1.0f, 0.04f)) : 0);
			const ImVec4 borderColor = enabled ? (hovered ? kActiveWhite : accentColor) : WithAlpha(kDividerColor, 0.45f);
			const ImVec4 textColor = enabled ? (hovered ? kActiveWhite : accentColor) : WithAlpha(kMutedGray, 0.45f);
			drawList->AddRect(buttonMin, buttonMax, ToColor(borderColor), 0.0f, 0, 1.0f);
			const float textWidth = MeasureTextWidth(m_fonts.revision, kRevisionFontSize, label);
			drawList->AddText(m_fonts.revision, kRevisionFontSize, ImVec2(buttonMin.x + ((size.x - textWidth) * 0.5f), buttonMin.y + 10.0f), ToColor(textColor), label);
			return enabled && ImGui::IsItemClicked(ImGuiMouseButton_Left);
		};

		std::vector<IntegrityRow> rows;
		rows.reserve(7);
		auto pushRow = [&](std::string item, const char* status, const ImVec4& statusColor)
		{
			rows.push_back({ std::move(item), status, statusColor });
		};

		pushRow(
			pathVerified ? "[OK] GAME PATH // executable resolved" : "[!!] GAME PATH // configure Endfield executable",
			pathVerified ? "PASS" : "FAIL",
			pathVerified ? kLatencyGreen : kModsFailureRed);

		if (modLoaderTargetReady)
		{
			pushRow("[OK] EFMI TARGET // directory reachable", "PASS", kLatencyGreen);
		}
		else if (snapshot.isInstallingModLoader)
		{
			pushRow("[..] EFMI TARGET // install in progress", "WAIT", kModsAmber);
		}
		else if (!modLoaderConfigured)
		{
			pushRow("[..] EFMI TARGET // select install directory", "WAIT", kModsAmber);
		}
		else
		{
			pushRow("[!!] EFMI TARGET // directory missing on disk", "FAIL", kModsFailureRed);
		}

		if (efmiCoreReady)
		{
			pushRow("[OK] EFMI CORE // marker + d3dx.ini present", "PASS", kLatencyGreen);
		}
		else if (snapshot.isInstallingModLoader)
		{
			pushRow("[..] EFMI CORE // files deploying", "WAIT", kModsAmber);
		}
		else if (!modLoaderConfigured)
		{
			pushRow("[..] EFMI CORE // waiting for target", "WAIT", kModsAmber);
		}
		else if (!modLoaderTargetReady)
		{
			pushRow("[!!] EFMI CORE // target directory unavailable", "FAIL", kModsFailureRed);
		}
		else
		{
			pushRow("[!!] EFMI CORE // missing marker or d3dx.ini", "FAIL", kModsFailureRed);
		}

		if (efmiRuntimeReady)
		{
			pushRow("[OK] EFMI RUNTIME // d3d11.dll + compiler ready", "PASS", kLatencyGreen);
		}
		else if (snapshot.isInstallingModLoader)
		{
			pushRow("[..] EFMI RUNTIME // libraries deploying", "WAIT", kModsAmber);
		}
		else if (!modLoaderConfigured)
		{
			pushRow("[..] EFMI RUNTIME // waiting for target", "WAIT", kModsAmber);
		}
		else if (!modLoaderTargetReady)
		{
			pushRow("[!!] EFMI RUNTIME // target directory unavailable", "FAIL", kModsFailureRed);
		}
		else
		{
			pushRow("[!!] EFMI RUNTIME // missing d3d11.dll or compiler", "FAIL", kModsFailureRed);
		}

		if (efmiFoldersReady)
		{
			pushRow("[OK] EFMI FOLDERS // Mods + ShaderFixes ready", "PASS", kLatencyGreen);
		}
		else if (snapshot.isInstallingModLoader)
		{
			pushRow("[..] EFMI FOLDERS // directories deploying", "WAIT", kModsAmber);
		}
		else if (!modLoaderConfigured)
		{
			pushRow("[..] EFMI FOLDERS // waiting for target", "WAIT", kModsAmber);
		}
		else if (!modLoaderTargetReady)
		{
			pushRow("[!!] EFMI FOLDERS // target directory unavailable", "FAIL", kModsFailureRed);
		}
		else
		{
			pushRow("[!!] EFMI FOLDERS // Mods or ShaderFixes missing", "FAIL", kModsFailureRed);
		}

		if (xxmiLauncherReady)
		{
			pushRow("[OK] XXMI LAUNCHER // executable cached", "PASS", kLatencyGreen);
		}
		else if (snapshot.isInstallingModLoader)
		{
			pushRow("[..] XXMI LAUNCHER // bundle deploying", "WAIT", kModsAmber);
		}
		else if (!modLoaderConfigured)
		{
			pushRow("[..] XXMI LAUNCHER // install loader bundle", "WAIT", kModsAmber);
		}
		else
		{
			pushRow("[!!] XXMI LAUNCHER // executable missing", "FAIL", kModsFailureRed);
		}

		if (xxmiPackageReady)
		{
			pushRow("[OK] XXMI PACKAGE // manifest + DLLs intact", "PASS", kLatencyGreen);
		}
		else if (snapshot.isInstallingModLoader)
		{
			pushRow("[..] XXMI PACKAGE // package files deploying", "WAIT", kModsAmber);
		}
		else if (!modLoaderConfigured)
		{
			pushRow("[..] XXMI PACKAGE // waiting for loader install", "WAIT", kModsAmber);
		}
		else if (!xxmiLauncherReady)
		{
			pushRow("[!!] XXMI PACKAGE // launcher bundle unavailable", "FAIL", kModsFailureRed);
		}
		else
		{
			pushRow("[!!] XXMI PACKAGE // missing manifest or core DLLs", "FAIL", kModsFailureRed);
		}

		if (ImGui::BeginTable("IntegrityTable", 2, ImGuiTableFlags_None, ImVec2(panelWidth, tableHeight)))
		{
			ImGui::TableSetupColumn("Item", ImGuiTableColumnFlags_WidthStretch);
			ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, 96.0f);
			for (const IntegrityRow& row : rows)
			{
				constexpr float rowHeight = 28.0f;
				ImGui::TableNextRow(ImGuiTableRowFlags_None, rowHeight);
				ImGui::TableSetColumnIndex(0);
				const float rowTop = ImGui::GetCursorScreenPos().y;
				ImGui::PushFont(m_fonts.telemetry);
				ImGui::TextColored(kActiveWhite, "%s", row.item.c_str());
				ImGui::PopFont();

				ImGui::TableSetColumnIndex(1);
				const float statusWidth = MeasureTextWidth(m_fonts.telemetry, kTelemetryFontSize, row.status.c_str());
				const float blockWidth = statusWidth + 12.0f;
				const float statusOffset = (std::max)(0.0f, ImGui::GetContentRegionAvail().x - blockWidth);
				ImGui::SetCursorPosX(ImGui::GetCursorPosX() + statusOffset);
				const ImVec2 statusTextPos = ImGui::GetCursorScreenPos();
				drawList->AddRectFilled(
					ImVec2(statusTextPos.x - 6.0f, rowTop + 5.0f),
					ImVec2(statusTextPos.x + statusWidth + 6.0f, rowTop + 21.0f),
					ToColor(WithAlpha(row.statusColor, 0.14f)));
				ImGui::PushFont(m_fonts.telemetry);
				ImGui::TextColored(row.statusColor, "%s", row.status.c_str());
				ImGui::PopFont();

				drawList->AddLine(
					ImVec2(contentMin.x, rowTop + rowHeight),
					ImVec2(contentMin.x + panelWidth, rowTop + rowHeight),
					IM_COL32(21, 21, 21, 255),
					1.0f);
			}
			ImGui::EndTable();
		}

		ImGui::Dummy(ImVec2(0.0f, advisorySpacing));
		ImGui::PushFont(m_fonts.revision);
		ImGui::TextColored(kMutedGray, "%s", GetLocalizedText("mods.common.loader_target", "MOD LOADER TARGET"));
		ImGui::PopFont();
		ImGui::PushFont(m_fonts.telemetry);
		ImGui::PushTextWrapPos(ImGui::GetCursorPos().x + panelWidth);
		ImGui::TextColored(snapshot.modLoaderInstallPathLabel.empty() ? kSubLabelGray : kActiveWhite, "%s", snapshot.modLoaderInstallPathLabel.empty() ? GetLocalizedText("mods.common.not_configured", "NOT CONFIGURED") : snapshot.modLoaderInstallPathLabel.c_str());
		ImGui::PopTextWrapPos();
		ImGui::PopFont();

		ImGui::PushFont(m_fonts.revision);
		ImGui::TextColored(
			snapshot.modLoaderInstalled ? kModsTechGreen : (snapshot.isInstallingModLoader ? kModsAmber : kSubLabelGray),
			"%s",
			CompactLabel(snapshot.modLoaderStatusMessage.empty() ? std::string("Awaiting EFMI loader installation") : snapshot.modLoaderStatusMessage, 56).c_str());
		ImGui::PopFont();

		const float buttonGap = 8.0f;
		const float browseButtonWidth = 128.0f;
		const float installButtonWidth = (std::max)(96.0f, panelWidth - browseButtonWidth - buttonGap);
		const ImVec2 buttonOrigin = ImGui::GetCursorPos();
		const ImVec2 browseSize = ImVec2(browseButtonWidth, 34.0f);
		const ImVec2 installSize = ImVec2(installButtonWidth, 34.0f);
		ImGui::SetCursorPos(buttonOrigin);
		const bool browseClicked = renderChecklistButton("##ModsLoaderBrowse", GetLocalizedText("mods.integrity.select_target", "SELECT TARGET"), browseSize, !snapshot.isInstallingModLoader, kSubLabelGray);
		ImGui::SetCursorPos(ImVec2(buttonOrigin.x + browseButtonWidth + buttonGap, buttonOrigin.y));
		const std::string installLabel = snapshot.isInstallingModLoader
			? (std::string(GetLocalizedText("mods.integrity.installing", "INSTALLING")) + " " + std::to_string(FormatProgressPercent(snapshot.modLoaderInstallProgress)) + "%")
			: (snapshot.modLoaderInstalled ? std::string(GetLocalizedText("mods.integrity.reinstall_loader", "REINSTALL LOADER")) : std::string(GetLocalizedText("mods.integrity.install_loader", "INSTALL LOADER")));
		const bool installClicked = renderChecklistButton(
			"##ModsLoaderInstall",
			installLabel.c_str(),
			installSize,
			!snapshot.isInstallingModLoader && modLoaderConfigured,
			snapshot.modLoaderInstalled ? kModsTechGreen : kAccentOrange,
			snapshot.isInstallingModLoader ? snapshot.modLoaderInstallProgress : 0.0f);

		if (browseClicked && m_modsService)
		{
			const std::filesystem::path selectedPath = BrowseForFolderPath(snapshot.modLoaderInstallPath);
			if (!selectedPath.empty())
			{
				m_modsService->SetModLoaderInstallPath(selectedPath);
			}
		}

		if (installClicked && m_modsService)
		{
			m_modsService->InstallModLoader();
		}

		ImGui::Dummy(ImVec2(0.0f, advisorySpacing));
		std::string advisoryText;
		std::string advisoryStatus;
		ImVec4 advisoryColor = kWarningOrange;
		if (!snapshot.modLoaderLastError.empty())
		{
			advisoryText = "[!] " + CompactLabel(snapshot.modLoaderLastError, 56);
			advisoryStatus = "LOAD";
			advisoryColor = kWarningOrange;
		}
		else if (!snapshot.lastError.empty())
		{
			advisoryText = "[!] " + CompactLabel(snapshot.lastError, 56);
			advisoryStatus = "ERR";
			advisoryColor = kWarningOrange;
		}
		else if (snapshot.isInstallingModLoader)
		{
			advisoryText = "[i] " + CompactLabel(snapshot.modLoaderStatusMessage.empty() ? std::string("Installing EFMI mod loader") : snapshot.modLoaderStatusMessage, 56);
			advisoryStatus = "LOAD";
			advisoryColor = kModsAmber;
		}
		else if (!pathVerified)
		{
			advisoryText = "[!] Configure the Endfield executable before using EFMI or XXMI";
			advisoryStatus = "PATH";
			advisoryColor = kWarningOrange;
		}
		else if (!modLoaderConfigured)
		{
			advisoryText = "[i] Select an EFMI target folder before installing the loader bundle";
			advisoryStatus = "TARGET";
			advisoryColor = kSubLabelGray;
		}
		else if (!modLoaderTargetReady)
		{
			advisoryText = "[!] EFMI target directory is missing on disk";
			advisoryStatus = "TARGET";
			advisoryColor = kWarningOrange;
		}
		else if (!efmiCoreReady || !efmiRuntimeReady || !efmiFoldersReady)
		{
			advisoryText = "[!] EFMI target is incomplete - reinstall the loader bundle";
			advisoryStatus = "REPAIR";
			advisoryColor = kWarningOrange;
		}
		else if (!xxmiLauncherReady || !xxmiPackageReady)
		{
			advisoryText = "[!] XXMI bundle is incomplete - reinstall the loader bundle";
			advisoryStatus = "REPAIR";
			advisoryColor = kWarningOrange;
		}
		else if (snapshot.isRefreshing)
		{
			advisoryText = "[i] EFMI + XXMI ready // refreshing GameBanana feed";
			advisoryStatus = "SYNC";
			advisoryColor = kModsAmber;
		}
		else if (modLaunchChainReady)
		{
			advisoryText = "[OK] EFMI + XXMI launch chain ready";
			advisoryStatus = "READY";
			advisoryColor = kModsTechGreen;
		}
		else if (snapshot.hasLoaded)
		{
			advisoryText = "[OK] " + std::to_string(snapshot.entries.size()) + " live entries cached";
			advisoryStatus = "LIVE";
			advisoryColor = kModsTechGreen;
		}
		else
		{
			advisoryText = "[i] Awaiting first live sync";
			advisoryStatus = "IDLE";
			advisoryColor = kSubLabelGray;
		}

		ImGui::PushFont(m_fonts.revision);
		ImGui::TextColored(advisoryColor, "%s", advisoryText.c_str());
		const float warnWidth = MeasureTextWidth(m_fonts.telemetry, kTelemetryFontSize, advisoryStatus.c_str());
		ImGui::SameLine((std::max)(0.0f, panelWidth - warnWidth));
		ImGui::PushFont(m_fonts.telemetry);
		ImGui::TextColored(advisoryColor, "%s", advisoryStatus.c_str());
		ImGui::PopFont();
		ImGui::PopFont();
	}
	ImGui::End();
	ImGui::PopStyleColor(2);
	ImGui::PopStyleVar(3);
}
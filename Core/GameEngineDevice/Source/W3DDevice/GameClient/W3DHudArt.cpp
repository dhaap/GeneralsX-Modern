/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 Electronic Arts Inc.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

// GeneralsX @feature dhaap 26/12/2026 ModernHUD: HUD and menu images at four times their size (full-screen pages at two).
// Nothing is shipped: the pictures are made from the installed game's own textures by low-priority threads (HudArtUpscale.cpp) and
// kept in <user data>/HudArt. The key of a file is the source texture and its image list, so changed art makes a new file. Until a
// copy is ready, or if anything is missing, the original is drawn. Texture coordinates are fractions, so layout and clicks do not
// know about any of this.

#include "W3DDevice/GameClient/W3DHudArt.h"

#include "Common/GlobalData.h"
#include "GameClient/Image.h"
#include "W3DDevice/GameClient/HudArtUpscale.h"
#include "WW3D2/dx8wrapper.h"
#include "WW3D2/texture.h"
#include "WWLib/ffactory.h"
#include "WWLib/WWFILE.h"
#include "Common/FileSystem.h"
#include "Common/file.h"

#include <algorithm>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <filesystem>
#include "WWLib/GXFsPath.h"
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#ifdef __APPLE__
#include <pthread/qos.h>
#elif defined(__linux__)
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace
{
	const UnsignedInt FILE_MAGIC = 0x41485847;	// "GXHA"
	const UnsignedInt FILE_VERSION = 3;	// raise it when the pictures change
	const int LEVELS = 3;	// down to the original size: smaller ones would mix neighbours in the atlas
	const char *const MODEL_FILE = "Data\\HudArt\\realesr-animevideov3-x4.bin";

	// The match HUD, made ahead of time in this order. Everything else (menus, score screens) is made when it is first shown.
	const char *const Ahead[] = { "sacommandbar", "sucommandbar", "sncommandbar", "sacontrolbar", "sucontrolbar", "sncontrolbar",
		"scgameuserinterface", "scsmshelluserinterface", "sauserinterface", "suuserinterface", "snuserinterface", "ssuserinterface", "scpurchasepowers" };

	// Images that did not gain (independent review): soft shadows and glows of the badge, clock and lightning
	// animations, and paintings of smoke, sparks and wire. They are only enlarged.
	const char *const Untouched[] = { "scpchev", "scpclock", "scpcross", "scplightning", "scpdollar",
		"ssterroristcarbomb", "ssrepair2", "snnukecannon_l", "suelitegrd_l", "unitdestroyed" };

	struct Job
	{
		std::string name;
		std::vector<uint8_t> source;
		std::vector<HudArt::Rect> images;
		std::string folder;
		bool keepPixels = false;	///< someone wants to draw it now
		int w = 0, h = 0;
		std::vector<uint8_t> blocks;
		bool ok = false, cached = false;
	};
	typedef std::shared_ptr<Job> JobPtr;

	struct Entry
	{
		enum State { IDLE, AHEAD, LOADING, READY, FAILED } state = IDLE;
		std::vector<HudArt::Rect> images;
		TextureClass *texture = nullptr;
		bool wanted = false;	///< drawn while it was made ahead of time
	};

	std::map<std::string, Entry> s_entries;
	bool s_started = false, s_broken = false;
	std::deque<std::string> s_ahead;
	HudArt::Network s_network;
	std::vector<std::thread> s_threads;
	std::mutex s_lock;
	std::condition_variable s_wake;
	std::deque<JobPtr> s_urgent, s_later, s_done;
	std::atomic<bool> s_stop{ false };
	int s_made = 0, s_loaded = 0;
	size_t s_videoBytes = 0;

	std::string keyOf(const char *filename)
	{
		std::string s = filename;
		const size_t dot = s.rfind('.');
		if (dot != std::string::npos)
			s.resize(dot);
		for (char &c : s)
			c = (char)tolower((unsigned char)c);
		return s;
	}

	bool startsWith(const std::string &s, const char *prefix) { return s.compare(0, strlen(prefix), prefix) == 0; }

	// ------------------------------------------------------------------------------------------------ worker
	uint64_t hash(uint64_t h, const void *data, size_t size)
	{
		for (size_t i = 0; i < size; ++i)
			h = (h ^ ((const uint8_t *)data)[i]) * 1099511628211ull;
		return h;
	}

	size_t blockBytes(int w, int h)
	{
		size_t sum = 0;
		for (int l = 0; l < LEVELS; ++l)
			sum += (size_t)(((w >> l) + 3) / 4) * (((h >> l) + 3) / 4) * 16;
		return sum;
	}

	void work(Job &job)
	{
		HudArt::Picture picture;
		if (!HudArt::decode(job.source.data(), job.source.size(), picture) || picture.w > 2048 || picture.h > 2048)
			return;
		const int scale = picture.w >= 1024 && picture.h >= 1024 ? 2 : 4;
		uint64_t key = hash(14695981039346656037ull, &FILE_VERSION, sizeof(FILE_VERSION));
		key = hash(key, job.source.data(), job.source.size());
		key = hash(key, job.images.data(), job.images.size() * sizeof(HudArt::Rect));
		char tail[32];
		snprintf(tail, sizeof(tail), "_%016llx.dxt", (unsigned long long)key);
		// GeneralsX @bugfix dhaap 28/12/2026 The folder is under the user's Documents: build every path with GX_Fs_Path and
		// open files by the narrow name. A char string given to std::filesystem throws on Windows when the account
		// name has a non-ASCII letter, and this is a worker thread: the game ended in std::terminate.
		const std::string file = job.folder + "/" + job.name + tail;
		const std::filesystem::path path = GX_Fs_Path(file);
		job.w = picture.w * scale;
		job.h = picture.h * scale;
		const size_t bytes = blockBytes(job.w, job.h);
		UnsignedInt head[4] = { FILE_MAGIC, FILE_VERSION, (UnsignedInt)job.w, (UnsignedInt)job.h };

		std::error_code err;
		if (std::filesystem::file_size(path, err) == sizeof(head) + bytes && !err)
		{
			job.cached = true;
			if (!job.keepPixels)
			{
				job.ok = true;
				return;
			}
			if (FILE *f = fopen(file.c_str(), "rb"))
			{
				UnsignedInt read[4] = { 0 };
				job.blocks.resize(bytes);
				job.ok = fread(read, sizeof(read), 1, f) == 1 && memcmp(read, head, sizeof(head)) == 0 && fread(job.blocks.data(), bytes, 1, f) == 1;
				fclose(f);
			}
			if (job.ok)
				return;
			job.cached = false;
		}

		HudArt::Picture big;
		if (!HudArt::upscale(s_network, picture, job.images, scale, big, s_stop))
			return;
		HudArt::compress(big, LEVELS, job.blocks);
		job.ok = job.blocks.size() == bytes;
		if (!job.ok)
			return;
		std::filesystem::create_directories(GX_Fs_Path(job.folder), err);
		const std::string temp = file + ".tmp";	// a half-written file never gets the real name
		if (FILE *f = fopen(temp.c_str(), "wb"))
		{
			const bool written = fwrite(head, sizeof(head), 1, f) == 1 && fwrite(job.blocks.data(), bytes, 1, f) == 1;
			const bool closed = fclose(f) == 0;
			if (written && closed)
			{
				std::filesystem::rename(GX_Fs_Path(temp), path, err);
				const std::string mine = path.filename().string();	// copies made from older art or by an older version
				for (std::filesystem::directory_iterator it(GX_Fs_Path(job.folder), err), end; !err && it != end; it.increment(err))
				{
					const std::string other = it->path().filename().string();
					std::error_code ignored;
					if (other != mine && other.size() == mine.size() && other.compare(0, job.name.size() + 1, job.name + "_") == 0)
						std::filesystem::remove(it->path(), ignored);
				}
			}
			else
				std::filesystem::remove(GX_Fs_Path(temp), err);
		}
	}

	void workerLoop()
	{
		// the game always goes first
#ifdef __APPLE__
		pthread_set_qos_class_self_np(QOS_CLASS_UTILITY, 0);
#elif defined(__linux__)
		setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 10);
#endif
		for (;;)
		{
			JobPtr job;
			{
				std::unique_lock<std::mutex> hold(s_lock);
				s_wake.wait(hold, [] { return s_stop || !s_urgent.empty() || !s_later.empty(); });
				if (s_stop)
					return;
				std::deque<JobPtr> &from = s_urgent.empty() ? s_later : s_urgent;
				job = from.front();
				from.pop_front();
			}
			work(*job);
			job->source = std::vector<uint8_t>();
			std::lock_guard<std::mutex> hold(s_lock);
			s_done.push_back(job);
		}
	}

	// ------------------------------------------------------------------------------------------------ render thread
	bool readFile(const std::string &name, std::vector<uint8_t> &out)
	{
		file_auto_ptr file(_TheFileFactory, name.c_str());
		if (file.get() == nullptr || !file->Is_Available() || !file->Open(FileClass::READ))
			return false;
		const int size = file->Size();
		if (size <= 0)
			return false;
		out.resize(size);
		const bool ok = file->Read(out.data(), size) == size;
		file->Close();
		return ok;
	}

	bool queue(const std::string &name, Entry &entry, bool now)
	{
		JobPtr job = std::make_shared<Job>();
		if (!readFile(name + ".dds", job->source) && !readFile(name + ".tga", job->source))	// the engine's own order
		{
			entry.state = Entry::FAILED;
			return false;
		}
		job->name = name;
		job->images = entry.images;
		job->keepPixels = now;
		job->folder = std::string(TheGlobalData->getPath_UserData().str()) + "HudArt";
		entry.state = now ? Entry::LOADING : Entry::AHEAD;
		std::lock_guard<std::mutex> hold(s_lock);
		(now ? s_urgent : s_later).push_back(job);
		s_wake.notify_one();
		return true;
	}

	void start()
	{
		s_started = true;
		s_broken = true;
		if (TheMappedImageCollection == nullptr || TheFileSystem == nullptr)
			return;
		File *file = TheFileSystem->openFile(MODEL_FILE, File::READ | File::BINARY);
		if (file == nullptr)
			return;
		std::vector<uint8_t> model(std::max(0, (int)file->size()));
		const bool ok = !model.empty() && file->read(model.data(), (Int)model.size()) == (Int)model.size() && s_network.load(model.data(), model.size());
		file->close();
		if (!ok)
			return;

		for (unsigned i = 0; const Image *image = TheMappedImageCollection->Enum(i); ++i)
		{
			const ICoord2D *size = image->getTextureSize();
			if (BitIsSet(image->getStatus(), IMAGE_STATUS_RAW_TEXTURE) || image->getFilename().isEmpty() || size->x <= 0 || size->y <= 0)
				continue;
			std::vector<HudArt::Rect> &images = s_entries[keyOf(image->getFilename().str())].images;
			const std::string name = keyOf(image->getName().str());
			if (std::any_of(std::begin(Untouched), std::end(Untouched), [&](const char *p) { return startsWith(name, p); }))
				continue;
			const Region2D *uv = image->getUV();
			const HudArt::Rect r = { (int)(uv->lo.x * size->x + 0.5f), (int)(uv->lo.y * size->y + 0.5f), (int)(uv->hi.x * size->x + 0.5f), (int)(uv->hi.y * size->y + 0.5f) };
			images.push_back(r);
		}
		for (const char *prefix : Ahead)
			for (const auto &e : s_entries)
				if (startsWith(e.first, prefix))
					s_ahead.push_back(e.first);
		s_broken = false;
		const unsigned cores = std::thread::hardware_concurrency();
		s_stop = false;
		for (unsigned i = 0; i < std::min(3u, std::max(1u, cores / 4)); ++i)
			s_threads.emplace_back(workerLoop);
	}

	bool upload(const Job &job, Entry &entry)
	{
		TextureClass *texture = NEW_REF(TextureClass, (job.w, job.h, WW3D_FORMAT_DXT5, MIP_LEVELS_3));
		texture->Get_Filter().Set_U_Addr_Mode(TextureFilterClass::TEXTURE_ADDRESS_CLAMP);
		texture->Get_Filter().Set_V_Addr_Mode(TextureFilterClass::TEXTURE_ADDRESS_CLAMP);
		const uint8_t *from = job.blocks.data();
		for (int l = 0; l < LEVELS; ++l)
		{
			IDirect3DSurface8 *surface = texture->Get_D3D_Surface_Level(l);
			D3DLOCKED_RECT lock;
			if (surface == nullptr || FAILED(surface->LockRect(&lock, nullptr, 0)))
			{
				if (surface)
					surface->Release();
				REF_PTR_RELEASE(texture);
				return false;
			}
			const size_t row = (size_t)(((job.w >> l) + 3) / 4) * 16;
			for (int y = 0; y < ((job.h >> l) + 3) / 4; ++y, from += row)
				memcpy((uint8_t *)lock.pBits + (size_t)y * lock.Pitch, from, row);
			surface->UnlockRect();
			surface->Release();
		}
		entry.texture = texture;
		s_videoBytes += job.blocks.size();
		return true;
	}
}

TextureClass *W3DHudArt::find(const char *filename, TextureClass *original)
{
	if (TheGlobalData == nullptr || !TheGlobalData->isModernHUD() || !s_started || s_broken)
		return nullptr;
	const auto found = s_entries.find(keyOf(filename));
	if (found == s_entries.end())
		return nullptr;
	Entry &entry = found->second;
	if (entry.state == Entry::READY)
		return entry.texture;
	if (entry.state == Entry::IDLE)
	{
		if (original != nullptr && !original->Is_Initialized())
			original->Init();	// the classic view must find it in memory
		queue(found->first, entry, true);
	}
	else if (entry.state == Entry::AHEAD)
		entry.wanted = true;
	return nullptr;
}

void W3DHudArt::update()
{
	if (TheGlobalData == nullptr || (!s_started && !TheGlobalData->isModernHUD()))
		return;
	if (!s_started)
		start();
	if (s_broken)
		return;
	JobPtr job;
	size_t waiting;
	{
		std::lock_guard<std::mutex> hold(s_lock);
		waiting = s_later.size() + s_urgent.size();
		if (!s_done.empty())	// one a frame: an upload is about 5 MB
		{
			job = s_done.front();
			s_done.pop_front();
		}
	}
	if (job)
	{
		Entry &entry = s_entries[job->name];
		++(job->cached ? s_loaded : s_made);
		if (!job->ok)
			entry.state = Entry::FAILED;
		else if (!job->keepPixels && !entry.wanted)
			entry.state = Entry::IDLE;	// waits on disk
		else if (job->blocks.empty())
			queue(job->name, entry, true);
		else
			entry.state = upload(*job, entry) ? Entry::READY : Entry::FAILED;
	}
	else if (waiting == 0 && !s_ahead.empty())
	{
		const std::string name = s_ahead.front();
		s_ahead.pop_front();
		Entry &entry = s_entries[name];
		if (entry.state == Entry::IDLE)
			queue(name, entry, false);
	}
}

void W3DHudArt::shutdown()
{
	{
		std::lock_guard<std::mutex> hold(s_lock);
		s_stop = true;
		s_wake.notify_all();
	}
	for (std::thread &t : s_threads)
		t.join();
	s_threads.clear();
	s_urgent.clear();
	s_later.clear();
	s_done.clear();
	s_ahead.clear();
	for (auto &e : s_entries)
		REF_PTR_RELEASE(e.second.texture);
	s_entries.clear();
	s_started = false;
	s_videoBytes = 0;
}

std::string W3DHudArt::status()
{
	int count[5] = { 0 };
	std::string ready, failed;
	for (const auto &e : s_entries)
	{
		++count[e.second.state];
		if (e.second.state == Entry::READY)
			ready += " " + e.first;
		if (e.second.state == Entry::FAILED)
			failed += " " + e.first;
	}
	return std::string(s_broken ? "off" : "ok") + " drawn=" + std::to_string(count[Entry::READY]) + " working=" + std::to_string(count[Entry::AHEAD] + count[Entry::LOADING])
		+ " ahead=" + std::to_string(s_ahead.size()) + " made=" + std::to_string(s_made) + " fromdisk=" + std::to_string(s_loaded) + " videoMB=" + std::to_string(s_videoBytes >> 20)
		+ " failed=[" + failed + " ] ready=[" + ready + " ]";
}

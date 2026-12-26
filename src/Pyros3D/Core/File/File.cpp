//============================================================================
// Name        : File.cpp
// Author      : Duarte Peixinho
// Version     :
// Copyright   : ;)
// Description : Creates a File - PC/MAC/Linux version
//============================================================================

#include <Pyros3D/Core/File/File.h>
#include <algorithm>

namespace p3d {

#if !defined(ANDROID)
	bool File::OpenToRead(const std::string &filename)
	{
		opened = false; streamed = true; windowAt = 0; positionStream = 0; size = 0;
		data.clear();
		file = fopen(filename.c_str(), "rb");
		long sz = -1;
		if (file != NULL && fseek(file, 0, SEEK_END) == 0) sz = ftell(file);
		if (sz < 0 || fseek(file, 0, SEEK_SET) != 0)
		{
			if (file != NULL) fclose(file);
			file = NULL;
			echo("Error: Couldn't Open File: " + filename);
			return false;
		}
		size = (uint32)sz;
		opened = true;
		return true;
	}

	bool File::ReadStreamed(char* to, size_t n)
	{
		static const size_t kWindow = 1 << 20;
		while (n > 0)
		{
			if (windowAt < data.size())
			{
				const size_t k = std::min(n, data.size() - windowAt);
				memcpy(to, &data[windowAt], k); windowAt += k; to += k; n -= k;
				continue;
			}
			// (more than a window's worth: straight to where it goes)
			if (n >= kWindow) { const size_t k = fread(to, 1, n, file); if (k == 0) return false; to += k; n -= k; continue; }
			data.resize(kWindow); windowAt = 0;
			data.resize(fread(&data[0], 1, kWindow, file));
			if (data.empty()) return false;
		}
		return true;
	}

	bool File::Open(const std::string &filename, bool write)
	{
		opened = false;
		streamed = false;
		data.clear();
		positionStream = 0;
		file = fopen(filename.c_str(), (write ? "wb" : "rb"));
		if (file == NULL)
		{
			echo("Error: Couldn't Open File: " + filename);
			return false;
		}

		if (write)
		{
			// Writers only fwrite(); keep an empty in-memory buffer.
			opened = true;
			return true;
		}

		// Old path resized +1024 and fread in a loop. For island.p3dm (~16MB)
		// that is ~16k realloc/copies (O(n²) memcpy) and the editor appeared
		// hung until the process was killed. Size the buffer once, then read.
		if (fseek(file, 0, SEEK_END) != 0)
		{
			fclose(file);
			file = NULL;
			echo("Error: Couldn't Open File: " + filename);
			return false;
		}
		const long sz = ftell(file);
		if (sz < 0)
		{
			fclose(file);
			file = NULL;
			echo("Error: Couldn't Open File: " + filename);
			return false;
		}
		if (fseek(file, 0, SEEK_SET) != 0)
		{
			fclose(file);
			file = NULL;
			echo("Error: Couldn't Open File: " + filename);
			return false;
		}

		data.resize((size_t)sz);
		size_t got = 0;
		while (got < (size_t)sz)
		{
			const size_t n = fread(&data[got], 1, (size_t)sz - got, file);
			if (n == 0)
				break;
			got += n;
		}
		data.resize(got);
		positionStream = 0;
		opened = true;
		return true;
	}

	void File::Read(const char* src, const uint32 size)
	{
		if (!opened || size == 0)
			return;
		if (streamed)
		{
			if ((uint64)positionStream + size > this->size || !ReadStreamed((char*)src, size)) { echo("ERROR: File::Read past end of file"); return; }
			positionStream += size;
			return;
		}
		if (positionStream + (uint32)size > (uint32)data.size())
		{
			echo("ERROR: File::Read past end of buffer");
			return;
		}
		memcpy((char*)src, &data[positionStream], size);
		positionStream += size;
	}

	void File::Write(const char* src, const uint32 size)
	{
		if (opened)
			fwrite(src, 1, size, file);
	}

	void File::Rewind()
	{
		if (opened)
			positionStream = 0;
		if (opened && streamed) { data.clear(); windowAt = 0; fseek(file, 0, SEEK_SET); }
	}

	const uint32 File::Size() const
	{
		return streamed ? size : (uint32)data.size();
	}

	std::vector<uchar> &File::GetData()
	{
		return data;
	}

	void File::Close()
	{
		if (opened)
		{
			fclose(file);
			file = NULL;
			data.clear();
			positionStream = 0;
			opened = false;
		}
	}
#endif
}

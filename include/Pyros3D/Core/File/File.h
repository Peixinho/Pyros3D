//============================================================================
// Name        : File.h
// Author      : Duarte Peixinho
// Version     :
// Copyright   : ;)
// Description : File
//============================================================================

#ifndef FILE_H
#define FILE_H

#ifdef _WIN32 
#define _CRT_SECURE_NO_DEPRECATE 
#endif
#include <stdio.h>
#include <vector>
#include <string>
#include <string.h>
#include <Pyros3D/Core/Math/Math.h>
#include <Pyros3D/Core/Logs/Log.h>

namespace p3d {

	class PYROS3D_API File {
	public:

		File() {}
		virtual ~File() {}

		bool Open(const std::string &filename, bool write = false);
#if !defined(ANDROID)
		// To be read from its start to its end and no other way: a megabyte of it in memory at a time, not the whole file - a
		// model of 300 MB was that much in one piece, on top of what is made from it (a browser's game has 4 GB, in pieces by
		// then). Size() is the file's; GetData() has nothing; Rewind() goes back to the start
		bool OpenToRead(const std::string &filename);
#endif
		void Write(const char* src, const uint32 size);
		void Read(const char* src, const uint32 size);
		void Rewind();
		void Close();
		const uint32 Size() const;
		std::vector<uchar> &GetData();

	private:

		FILE* file;
		std::vector<uchar> data;
		uint32 size;
		uint32 positionStream;
		bool opened;
#if !defined(ANDROID)
		bool streamed = false;
		size_t windowAt = 0;            // (streamed: how far into `data`, the part in memory, the reader is)
		bool ReadStreamed(char* to, size_t n);
#endif
	};
};

#endif /* FILE_H */
// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef DIRASDSK_HH
#define DIRASDSK_HH

#include "DiskImageUtils.hh"
#include "EmuTime.hh"
#include "FileOperations.hh"
#include "SectorBasedDisk.hh"

#include "StringOp.hh"
#include "hash_map.hh"
#include "hash_set.hh"
#include "xxhash.hh"

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace openmsx {

class DiskChanger;
class CliComm;

class DirAsDSK final : public SectorBasedDisk
{
public:
	enum class SyncMode : uint8_t { READONLY, FULL };
	enum class BootSectorType : uint8_t { DOS1, DOS2 };

public:
	DirAsDSK(DiskChanger& diskChanger, CliComm& cliComm,
	         const Filename& hostDir, SyncMode syncMode,
	         BootSectorType bootSectorType);

	// SectorBasedDisk
	void readSectorImpl (size_t sector,       SectorBuffer& buf) override;
	void writeSectorImpl(size_t sector, const SectorBuffer& buf) override;
	[[nodiscard]] bool isWriteProtectedImpl() const override;
	[[nodiscard]] bool hasChanged() const override;
	void checkCaches() override;

private:
	struct DirIndex {
		DirIndex() = default;
		DirIndex(unsigned sector_, unsigned idx_)
			: sector(sector_), idx(idx_) {}
		[[nodiscard]] constexpr bool operator==(const DirIndex&) const = default;

		unsigned sector;
		unsigned idx;
	};
	struct HashDirIndex {
		auto operator()(const DirIndex& d) const {
			std::hash<unsigned> subHasher;
			return 31 * subHasher(d.sector)
			          + subHasher(d.idx);
		}
	};
	struct MapDir {
		std::string hostName; // path relative to 'hostDir'
		// The following two are used to detect changes in the host
		// file compared to the last host->virtual-disk sync, or to
		// our own last write to the host file.
		time_t mtime; // Modification time of host file at the time of
		              // the last sync or our last write.
		size_t filesize; // Host file size, normally the same as msx
		                 // filesize, except when the host file was
		                 // truncated.
	};

	[[nodiscard]] std::span<SectorBuffer> fat();
	[[nodiscard]] std::span<SectorBuffer> fat2();
	[[nodiscard]] MSXDirEntry& msxDir(DirIndex dirIndex);
	void writeFATSector (unsigned sector, const SectorBuffer& buf);
	void writeDIRSector (unsigned sector, DirIndex dirDirIndex,
	                     const SectorBuffer& buf);
	void writeDataSector(unsigned sector, const SectorBuffer& buf);
	void writeDIREntry(DirIndex dirIndex, DirIndex dirDirIndex,
	                   const MSXDirEntry& newEntry);
	void syncWithHost();
	void checkDeletedHostFiles();
	void deleteMSXFile(DirIndex dirIndex);
	void deleteMSXFilesInDir(unsigned msxDirSector);
	void freeFATChain(unsigned cluster);
	void addNewHostFiles(const std::string& hostSubDir, unsigned msxDirSector);
	void adoptHostNameCase(std::string_view hostSubDir, std::span<const std::string> hostNames);
	void addNewDirectory(const std::string& hostSubDir, const std::string& hostName,
	                     unsigned msxDirSector, const FileOperations::Stat& fst);
	void addNewHostFile(const std::string& hostSubDir, const std::string& hostName,
	                    unsigned msxDirSector, const FileOperations::Stat& fst);
	[[nodiscard]] DirIndex fillMSXDirEntry(
		const std::string& hostSubDir, const std::string& hostName,
		unsigned msxDirSector);
	[[nodiscard]] std::optional<DirIndex> findFreeDirEntry(unsigned& msxDirSector);
	[[nodiscard]] DirIndex getFreeDirEntry(unsigned msxDirSector);
	[[nodiscard]] DirIndex findHostFileInDSK(std::string_view hostName) const;
	[[nodiscard]] bool checkFileUsedInDSK(std::string_view hostName) const;
	[[nodiscard]] unsigned nextMsxDirSector(unsigned sector);
	[[nodiscard]] bool checkMSXFileExists(std::span<const char, 11> msxfilename,
	                                      unsigned msxDirSector);
	void checkModifiedHostFiles();
	void setMSXTimeStamp(DirIndex dirIndex, const FileOperations::Stat& fst);
	void importHostFile(DirIndex dirIndex, const FileOperations::Stat& fst);
	void exportToHost(DirIndex dirIndex, DirIndex dirDirIndex);
	void exportToHostDir (DirIndex dirIndex, const std::string& hostName);
	void exportToHostFile(DirIndex dirIndex, const std::string& hostName);
	void updateHostFileStat(MapDir& mapDir) const;
	[[nodiscard]] unsigned findNextFreeCluster(unsigned cluster);
	[[nodiscard]] unsigned findFirstFreeCluster();
	[[nodiscard]] unsigned getFreeCluster();
	[[nodiscard]] unsigned countFreeClusters();
	[[nodiscard]] unsigned countClustersInChain(unsigned cluster);
	[[nodiscard]] unsigned clustersForSize(size_t size) const;
	[[nodiscard]] bool addNotImported(const std::string& hostName);
	[[nodiscard]] unsigned readFAT(unsigned cluster);
	void writeFAT12(unsigned cluster, unsigned val);
	void exportFileFromFATChange(unsigned cluster, std::span<SectorBuffer> oldFAT);
	[[nodiscard]] std::optional<std::pair<unsigned, unsigned>> getChainStart(unsigned cluster);
	[[nodiscard]] std::optional<DirIndex> isDirSector(unsigned sector);

	struct DirEntryForClusterResult {
		DirIndex dirIndex;
		DirIndex dirDirIndex;
	};
	[[nodiscard]] std::optional<DirEntryForClusterResult> getDirEntryForCluster(unsigned cluster);

	void unmapHostFiles(unsigned msxDirSector);
	template<typename FUNC> bool scanMsxDirs(
		FUNC&& func, unsigned msxDirSector);
	friend struct NullScanner;
	friend struct DirScanner;
	friend struct IsDirSector;
	friend struct DirEntryForCluster;
	friend struct UnmapHostFiles;

	// internal helper functions
	[[nodiscard]] unsigned readFATHelper(std::span<const SectorBuffer> fat, unsigned cluster) const;
	void writeFATHelper(std::span<SectorBuffer> fat, unsigned cluster, unsigned val) const;
	[[nodiscard]] unsigned clusterToSector(unsigned cluster) const;
	[[nodiscard]] std::pair<unsigned, unsigned> sectorToClusterOffset(unsigned sector) const;
	[[nodiscard]] unsigned sectorToCluster(unsigned sector) const;

	// One of the standard 9-sectors/track MSX disk formats, selected from the
	// drive's track-count and number of sides (see getDiskFormat()).
	struct DiskFormat {
		uint8_t mediaDescriptor;
		unsigned sectorsPerCluster;
		unsigned sectorsPerDir; // number of sectors in the root directory
	};
	[[nodiscard]] static DiskFormat getDiskFormat(unsigned numTracks, bool doubleSided);

private:
	DiskChanger& diskChanger; // used to query time / report disk change
	CliComm& cliComm; // TODO don't use CliComm to report errors/warnings
	const std::string hostDir;
	const SyncMode syncMode;

	EmuTime lastAccess = EmuTime::zero(); // last time there was a sector read/write

	// For each directory entry that has a mapped host file/directory we
	// store the name, last modification time and size of the corresponding
	// host file/dir.
	using MapDirs = hash_map<DirIndex, MapDir, HashDirIndex>;
	MapDirs mapDirs;

	// The host files (paths relative to 'hostDir') that are not on the
	// virtual disk because they don't fit. Rebuilt at every sync, and used
	// until the next one: a new MSX file must not overwrite one of these,
	// also not with a name in a different case (on a case-insensitive host
	// file system), so the names are compared case-insensitively.
	hash_set<std::string, std::identity, XXHasher_IgnoreCase, StringOp::casecmp> notImported;
	// The same set from the sync before: a file that was in it already got
	// a warning. Both sets only hold the files that don't fit now, so they
	// don't grow over time.
	hash_set<std::string, std::identity, XXHasher_IgnoreCase, StringOp::casecmp> prevNotImported;

	// Disk format/geometry, derived from the drive's track-count and #sides.
	const DiskFormat diskFormat;
	const unsigned sectorsPerCluster;
	const unsigned sectorsPerDir;
	// varying root parameters
	const unsigned nofSectors;
	const unsigned nofSectorsPerFat;
	// parameters that depend on these and thus also vary
	const unsigned firstSector2ndFAT;
	const unsigned firstDirSector;
	const unsigned firstDataSector;
	const unsigned maxCluster; // First cluster number that can NOT be used anymore.

	// Storage for the whole virtual disk.
	std::vector<SectorBuffer> sectors;
};

} // namespace openmsx

#endif

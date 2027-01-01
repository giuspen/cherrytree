#!/bin/bash
set -e

ARG1_VAL_LOWER="$(echo ${1} | tr [:upper:] [:lower:])"
ARG2_VAL_LOWER="$(echo ${2} | tr [:upper:] [:lower:])"
ARG3_VAL_LOWER="$(echo ${3} | tr [:upper:] [:lower:])"
MAKE_DEB=""
MAKE_RPM=""
MAKE_APPIMAGE=""
BUNDLED_SPDLOG_FMT=""
NO_TESTS=""
NO_DEPRECATED=""
WITH_GTK4=""
WITH_LIBXMLPP5=""
RET_VAL=""

[ -n "${MINGW_PACKAGE_PREFIX}" ] && WITH_LIBXMLPP5="Y"

f_any_argument_matches () {
  if [ "${ARG1_VAL_LOWER}" == "$1" ] || [ "${ARG2_VAL_LOWER}" == "$1" ] || [ "${ARG3_VAL_LOWER}" == "$1" ]
  then
    RET_VAL="1"
  elif [ -n "$2" ] && ( [ "${ARG1_VAL_LOWER}" == "$2" ] || [ "${ARG2_VAL_LOWER}" == "$2" ] || [ "${ARG3_VAL_LOWER}" == "$2" ] )
  then
    RET_VAL="2"
  elif [ -n "$3" ] && ( [ "${ARG1_VAL_LOWER}" == "$3" ] || [ "${ARG2_VAL_LOWER}" == "$3" ] || [ "${ARG3_VAL_LOWER}" == "$3" ] )
  then
    RET_VAL="3"
  else
    RET_VAL=""
  fi
}

f_any_argument_matches "help" "--help" "-h"
if [ -n "${RET_VAL}" ]
then
  echo "$0 [dbg|debug|rel|release] [gtk4|gtkmm4] [xmlpp5|xml++5] [notest|notests] [bundledspdfmt] [deb|debian] [rpm] [appimage]"
  exit 0
fi

f_any_argument_matches "notests" "notest"
[ -n "${RET_VAL}" ] && NO_TESTS="Y"

f_any_argument_matches "nodeprecated" "nodeprec"
[ -n "${RET_VAL}" ] && NO_DEPRECATED="Y"

f_any_argument_matches "deb" "debian"
[ -n "${RET_VAL}" ] && MAKE_DEB="Y"

f_any_argument_matches "rpm"
[ -n "${RET_VAL}" ] && MAKE_RPM="Y"

f_any_argument_matches "gtk4" "gtkmm4"
[ -n "${RET_VAL}" ] && WITH_GTK4="Y"

if [ -n "${WITH_GTK4}" ]
then
  BUILD_DIR="build-gtk4"
else
  BUILD_DIR="build"
fi
mkdir -p "${BUILD_DIR}"
echo "BUILD_DIR=${BUILD_DIR}"

f_any_argument_matches "xmlpp5" "xml++5"
[ -n "${RET_VAL}" ] && WITH_LIBXMLPP5="Y"

f_any_argument_matches "appimage" "appimg"
[ -n "${RET_VAL}" ] && MAKE_APPIMAGE="Y"

f_any_argument_matches "bundledspdlog" "bundledfmt" "bundledspdfmt"
[ -n "${RET_VAL}" ] && BUNDLED_SPDLOG_FMT="Y"

if [ -n "${MAKE_DEB}" ] || [ -n "${MAKE_RPM}" ] || [ -n "${MAKE_APPIMAGE}" ] || [ -n "${MINGW_PACKAGE_PREFIX}" ]
then
  DEFAULT_BUILD_TYPE="Release"
else
  DEFAULT_BUILD_TYPE="Debug"
fi

f_any_argument_matches "debug" "dbg"
if [ -n "${RET_VAL}" ]
then
  CMAKE_BUILD_TYPE="Debug"
else
  f_any_argument_matches "release" "rel"
  [ -n "${RET_VAL}" ] && CMAKE_BUILD_TYPE="Release" || CMAKE_BUILD_TYPE=${DEFAULT_BUILD_TYPE}
fi

echo "CMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}"

if [ -f /etc/lsb-release ]
then
  DISTRIB_ID="$(grep DISTRIB_ID /etc/lsb-release | awk -F= '{print $2}')"
  DISTRIB_RELEASE="$(grep DISTRIB_RELEASE /etc/lsb-release | awk -F= '{print $2}')"
elif [ -f /etc/debian_version ]
then
  DISTRIB_ID="Debian"
    if grep -q sid /etc/debian_version
    then
      DISTRIB_RELEASE="$(cat /etc/debian_version | awk -F/ '{print $1}' | tr -d '\n')"
    else
      DISTRIB_RELEASE="$(cat /etc/debian_version | awk -F. '{print $1}' | tr -d '\n')"
    fi
elif [ -f /etc/fedora-release ]
then
  DISTRIB_ID="Fedora"
  DISTRIB_RELEASE="$(cat /etc/fedora-release | awk '{print $3}' | tr -d '\n')"
elif [ -f /etc/os-release ]
then
  DISTRIB_ID="$(grep ^ID= /etc/os-release | awk -F\" '{print $2}')"
  DISTRIB_RELEASE="$(grep ^VERSION_ID= /etc/os-release | awk -F\" '{print $2}')"
fi

if [ -n "${DISTRIB_ID}" ] && [ -n "${DISTRIB_RELEASE}" ]
then
  echo "Building on ${DISTRIB_ID} ${DISTRIB_RELEASE}"
  if [ "${DISTRIB_ID}" == "Ubuntu" ] && [[ "${DISTRIB_RELEASE}" =~ ^[0-9]+\.[0-9]+$ ]]
  then
    DISTRIB_RELEASE_MAJOR="${DISTRIB_RELEASE%%.*}"
    DISTRIB_RELEASE_MINOR="${DISTRIB_RELEASE#*.}"
    if (( 10#${DISTRIB_RELEASE_MAJOR} < 18 || (10#${DISTRIB_RELEASE_MAJOR} == 18 && 10#${DISTRIB_RELEASE_MINOR} <= 4) ))
    then
      BUNDLED_SPDLOG_FMT="Y"
    fi
    if (( 10#${DISTRIB_RELEASE_MAJOR} >= 26 ))
    then
      WITH_LIBXMLPP5="Y"
    fi
  elif [ "${DISTRIB_ID}" == "Debian" ] && [[ "${DISTRIB_RELEASE}" =~ ^[0-9]+$ ]] && (( 10#${DISTRIB_RELEASE} <= 10 ))
  then
    BUNDLED_SPDLOG_FMT="Y"
  elif [ "${DISTRIB_ID}" == "LinuxMint" ] && [[ "${DISTRIB_RELEASE}" =~ ^[0-9]+(\.[0-9]+)?$ ]] && (( 10#${DISTRIB_RELEASE%%.*} >= 23 ))
  then
    WITH_LIBXMLPP5="Y"
  fi
fi

[ -n "${BUNDLED_SPDLOG_FMT}" ] && EXTRA_CMAKE_FLAGS="${EXTRA_CMAKE_FLAGS} -DUSE_SHARED_FMT_SPDLOG=''"

if [[ "$OSTYPE" == "darwin"* ]]
then
  export PKG_CONFIG_PATH="/usr/local/opt/icu4c/lib/pkgconfig"
  NO_TESTS="Y"
  WITH_LIBXMLPP5="Y"
fi

if [ -n "${NO_TESTS}" ]
then
  EXTRA_CMAKE_FLAGS="${EXTRA_CMAKE_FLAGS} -DBUILD_TESTING=''"
else
  EXTRA_CMAKE_FLAGS="${EXTRA_CMAKE_FLAGS} -DBUILD_TESTING='ON' -DINSTALL_GTEST=''"
fi

if [ -n "${NO_DEPRECATED}" ]
then
  EXTRA_CMAKE_FLAGS="${EXTRA_CMAKE_FLAGS} -DNO_DEPRECATED='ON'"
fi

if [ -n "${WITH_GTK4}" ]
then
  EXTRA_CMAKE_FLAGS="${EXTRA_CMAKE_FLAGS} -DWITH_GTK4='ON'"
else
  EXTRA_CMAKE_FLAGS="${EXTRA_CMAKE_FLAGS} -DWITH_GTK4='OFF'"
fi

if [ -n "${WITH_LIBXMLPP5}" ]
then
  EXTRA_CMAKE_FLAGS="${EXTRA_CMAKE_FLAGS} -DWITH_LIBXMLPP5='ON'"
else
  EXTRA_CMAKE_FLAGS="${EXTRA_CMAKE_FLAGS} -DWITH_LIBXMLPP5='OFF'"
fi

if command -v ccache >/dev/null 2>&1
then
  echo "Detected ccache: enabling compiler caching."
  EXTRA_CMAKE_FLAGS="${EXTRA_CMAKE_FLAGS} -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache"
  if [ -z "${CCACHE_SLOPPINESS}" ]
  then
    export CCACHE_SLOPPINESS="pch_defines,time_macros"
  fi
else
  echo "ccache not found: compiler caching disabled (installing ccache can speed up rebuilds)."
  if command -v apt >/dev/null 2>&1 && { [ "${DISTRIB_ID}" == "Ubuntu" ] || [ "${DISTRIB_ID}" == "Debian" ] || [ "${DISTRIB_ID}" == "LinuxMint" ]; }
  then
    echo "  Suggested install command: sudo apt install ccache"
  elif command -v dnf >/dev/null 2>&1 && [ "${DISTRIB_ID}" == "Fedora" ]
  then
    echo "  Suggested install command: sudo dnf install ccache"
  elif [ -n "${MINGW_PACKAGE_PREFIX}" ] && command -v pacman >/dev/null 2>&1
  then
    echo "  Suggested install command: pacman -S ${MINGW_PACKAGE_PREFIX}-ccache"
  elif [[ "$OSTYPE" == "darwin"* ]] && command -v brew >/dev/null 2>&1
  then
    echo "  Suggested install command: brew install ccache"
  fi
fi

f_map_pkg_for_distro () {
  local mod="$1"
  if command -v apt >/dev/null 2>&1 && { [ "${DISTRIB_ID}" == "Ubuntu" ] || [ "${DISTRIB_ID}" == "Debian" ] || [ "${DISTRIB_ID}" == "LinuxMint" ]; }
  then
    case "${mod}" in
      gtkmm-4.0)       echo "libgtkmm-4.0-dev" ;;
      gtksourceview-5) echo "libgtksourceview-5-dev" ;;
      glibmm-2.68)     echo "libglibmm-2.68-dev" ;;
      pangomm-2.48)    echo "libpangomm-2.48-dev" ;;
      libspelling-1)   echo "libspelling-1-dev" ;;
      vte-2.91-gtk4)   echo "libvte-2.91-gtk4-dev" ;;
      gtkmm-3.0)       echo "libgtkmm-3.0-dev" ;;
      gtksourceview-4) echo "libgtksourceview-4-dev" ;;
      gtksourceview-3.0) echo "libgtksourceview-3.0-dev" ;;
      glibmm-2.4)      echo "libglibmm-2.4-dev" ;;
      pangomm-1.4)     echo "libpangomm-1.4-dev" ;;
      gspell-1)        echo "libgspell-1-dev" ;;
      libxml++-5.0)    echo "libxml++-5.0-dev" ;;
      libxml++-2.6)    echo "libxml++2.6-dev" ;;
      libxml-2.0)      echo "libxml2-dev" ;;
      sqlite3)         echo "libsqlite3-dev" ;;
      libcurl)         echo "libcurl4-openssl-dev" ;;
      uchardet)        echo "libuchardet-dev" ;;
      fribidi)         echo "libfribidi-dev" ;;
      fmt)             echo "libfmt-dev" ;;
      spdlog)          echo "libspdlog-dev" ;;
      vte-2.91)        echo "libvte-2.91-dev" ;;
    esac
  elif command -v dnf >/dev/null 2>&1 && [ "${DISTRIB_ID}" == "Fedora" ]
  then
    case "${mod}" in
      gtkmm-4.0)       echo "gtkmm4.0-devel" ;;
      gtksourceview-5) echo "gtksourceview5-devel" ;;
      libspelling-1)   echo "libspelling-devel" ;;
      vte-2.91-gtk4)   echo "vte291-gtk4-devel" ;;
      gtkmm-3.0)       echo "gtkmm30-devel" ;;
      gtksourceview-4) echo "gtksourceview4-devel" ;;
      gspell-1)        echo "gspell-devel" ;;
      libxml++-5.0)    echo "libxml++50-devel" ;;
      libxml++-2.6)    echo "libxml++-devel" ;;
      sqlite3)         echo "sqlite-devel" ;;
      libcurl)         echo "libcurl-devel" ;;
      uchardet)        echo "uchardet-devel" ;;
      fmt)             echo "fmt-devel" ;;
      spdlog)          echo "spdlog-devel" ;;
      vte-2.91)        echo "vte291-devel" ;;
    esac
  elif [ -n "${MINGW_PACKAGE_PREFIX}" ] && command -v pacman >/dev/null 2>&1
  then
    case "${mod}" in
      gtkmm-4.0)       echo "${MINGW_PACKAGE_PREFIX}-gtkmm-4.0" ;;
      gtksourceview-5) echo "${MINGW_PACKAGE_PREFIX}-gtksourceview5" ;;
      libspelling-1)   echo "${MINGW_PACKAGE_PREFIX}-libspelling" ;;
      gtkmm-3.0)       echo "${MINGW_PACKAGE_PREFIX}-gtkmm3" ;;
      gtksourceview-4) echo "${MINGW_PACKAGE_PREFIX}-gtksourceview4" ;;
      gspell-1)        echo "${MINGW_PACKAGE_PREFIX}-gspell" ;;
      libxml++-5.0)    echo "${MINGW_PACKAGE_PREFIX}-libxml++" ;;
      sqlite3)         echo "${MINGW_PACKAGE_PREFIX}-sqlite3" ;;
      libcurl)         echo "${MINGW_PACKAGE_PREFIX}-curl" ;;
      uchardet)        echo "${MINGW_PACKAGE_PREFIX}-uchardet" ;;
      fribidi)         echo "${MINGW_PACKAGE_PREFIX}-fribidi" ;;
      fmt)             echo "${MINGW_PACKAGE_PREFIX}-fmt" ;;
      spdlog)          echo "${MINGW_PACKAGE_PREFIX}-spdlog" ;;
    esac
  fi
}

f_run_cmake_with_dep_help () {
  local cmake_log
  cmake_log="$(mktemp)"
  local attempt=0
  local max_attempts=5
  local status=0

  while true
  do
    attempt=$((attempt + 1))
    set +e
    cmake .. -DCMAKE_C_COMPILER=gcc \
             -DCMAKE_CXX_COMPILER=g++ \
             -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE} \
             ${EXTRA_CMAKE_FLAGS} -GNinja 2>&1 | tee "${cmake_log}"
    status=${PIPESTATUS[0]}
    set -e
    [ "${status}" -eq 0 ] && break

    local missing_mods
    missing_mods="$(awk '
      /The following required packages were not found:/ { in_list=1; seen=0; next }
      in_list && /^[[:space:]]*-[[:space:]]+/ {
        mod=$2
        sub(/[<>=!].*$/, "", mod)
        print mod
        seen=1
        next
      }
      in_list && seen && /^$/ { in_list=0 }
    ' "${cmake_log}")"

    if [ -z "${missing_mods}" ]
    then
      break
    fi

    local install_pkgs=()
    local unmapped_mods=()
    local mod pkg
    while IFS= read -r mod
    do
      [ -z "${mod}" ] && continue
      pkg="$(f_map_pkg_for_distro "${mod}")"
      if [ -n "${pkg}" ]
      then
        install_pkgs+=("${pkg}")
      else
        unmapped_mods+=("${mod}")
      fi
    done <<< "${missing_mods}"

    local install_cmd=()
    if [ "${#install_pkgs[@]}" -gt 0 ]
    then
      if command -v apt >/dev/null 2>&1 && { [ "${DISTRIB_ID}" == "Ubuntu" ] || [ "${DISTRIB_ID}" == "Debian" ] || [ "${DISTRIB_ID}" == "LinuxMint" ]; }
      then
        install_cmd=(sudo apt install "${install_pkgs[@]}")
      elif command -v dnf >/dev/null 2>&1 && [ "${DISTRIB_ID}" == "Fedora" ]
      then
        install_cmd=(sudo dnf install "${install_pkgs[@]}")
      elif [ -n "${MINGW_PACKAGE_PREFIX}" ] && command -v pacman >/dev/null 2>&1
      then
        install_cmd=(pacman -S "${install_pkgs[@]}")
      fi
    fi

    echo "" >&2
    if [ "${#install_cmd[@]}" -gt 0 ]
    then
      echo "Missing dependency detected. Suggested install command:" >&2
      echo "  ${install_cmd[*]}" >&2
      if [ "${#unmapped_mods[@]}" -gt 0 ]
      then
        echo "Unmapped pkg-config module(s): ${unmapped_mods[*]} (see BUILDING.md)" >&2
      fi
      echo "See BUILDING.md for full dependency instructions." >&2
      if [ -t 0 ] && [ "${attempt}" -lt "${max_attempts}" ]
      then
        local reply=""
        read -r -p "Install missing dependencies now? [y/N] " reply || true
        if [[ "${reply}" =~ ^[Yy]([Ee][Ss])?$ ]]
        then
          "${install_cmd[@]}"
          echo "Retrying CMake configure..." >&2
          continue
        fi
      fi
    else
      echo "Missing pkg-config module(s): $(echo ${missing_mods})" >&2
      echo "See BUILDING.md for platform-specific package names." >&2
    fi
    break
  done

  rm -f "${cmake_log}"
  return "${status}"
}

git submodule update --init --recursive
cd "${BUILD_DIR}"
f_run_cmake_with_dep_help
if [[ "$OSTYPE" == "darwin"* ]]
then
  CPU_COUNT="$(sysctl -n hw.ncpu)"
  CPU_SOURCE="sysctl hw.ncpu"
  PAGE_SIZE="$(sysctl -n hw.pagesize)"
  AVAILABLE_PAGES="$(vm_stat | awk '/Pages free:|Pages inactive:|Pages speculative:/ { gsub("\\.", "", $NF); pages += $NF } END { print pages + 0 }')"
  AVAILABLE_MEMORY_MIB="$((AVAILABLE_PAGES * PAGE_SIZE / 1024 / 1024))"
  MEMORY_SOURCE="vm_stat (free, inactive, speculative pages)"
else
  CPU_COUNT="$(nproc)"
  CPU_SOURCE="nproc"
  if [ -r /proc/meminfo ]
  then
    AVAILABLE_MEMORY_KIB="$(awk '/^MemAvailable:/ { print $2 }' /proc/meminfo)"
    if [[ "${AVAILABLE_MEMORY_KIB}" =~ ^[0-9]+$ ]]
    then
      AVAILABLE_MEMORY_MIB="$((AVAILABLE_MEMORY_KIB / 1024))"
      MEMORY_SOURCE="/proc/meminfo MemAvailable"
    fi
  fi
  if [ -z "${AVAILABLE_MEMORY_MIB}" ] && [[ "$OSTYPE" == msys* || "$OSTYPE" == cygwin* || "$OSTYPE" == mingw* ]]
  then
    POWERSHELL_OUTPUT="$(powershell.exe -NoLogo -NoProfile -NonInteractive -Command '$ErrorActionPreference = "Stop"; try { $available = (Get-CimInstance -ClassName Win32_PerfRawData_PerfOS_Memory).AvailableBytes; if ($null -eq $available) { throw "AvailableBytes was empty" }; [Console]::Out.Write(([int64]($available / 1024)).ToString([Globalization.CultureInfo]::InvariantCulture) + ":AvailableBytes") } catch { $free = (Get-CimInstance -ClassName Win32_OperatingSystem).FreePhysicalMemory; [Console]::Out.Write(([int64]$free).ToString([Globalization.CultureInfo]::InvariantCulture) + ":FreePhysicalMemory") }' 2>&1 | tr -d '\r')"
    if [[ "${POWERSHELL_OUTPUT}" =~ ^([0-9]+):(AvailableBytes|FreePhysicalMemory)$ ]]
    then
      AVAILABLE_MEMORY_KIB="${BASH_REMATCH[1]}"
      AVAILABLE_MEMORY_MIB="$((AVAILABLE_MEMORY_KIB / 1024))"
      MEMORY_SOURCE="PowerShell ${BASH_REMATCH[2]}"
    else
      echo "Warning: PowerShell available-memory query returned unexpected output: ${POWERSHELL_OUTPUT}" >&2
    fi
  fi
fi

if [ -n "${AVAILABLE_MEMORY_MIB}" ]
then
  MEMORY_RESERVE_MIB=1024
  MEMORY_PER_JOB_MIB=1280
  MEMORY_JOBS="$(((AVAILABLE_MEMORY_MIB - MEMORY_RESERVE_MIB) / MEMORY_PER_JOB_MIB))"
  if [ "${MEMORY_JOBS}" -lt 1 ]
  then
    MEMORY_JOBS=1
  fi
  if [ "${CPU_COUNT}" -le "${MEMORY_JOBS}" ]
  then
    NUM_JOBS="${CPU_COUNT}"
    JOB_LIMIT_REASON="CPU count"
  else
    NUM_JOBS="${MEMORY_JOBS}"
    JOB_LIMIT_REASON="RAM limit"
  fi
  echo "Detected ${CPU_COUNT} CPUs via ${CPU_SOURCE} and ${AVAILABLE_MEMORY_MIB} MiB available RAM via ${MEMORY_SOURCE}."
  echo "Job caps: ${CPU_COUNT} by CPU, ${MEMORY_JOBS} by available RAM (${MEMORY_PER_JOB_MIB} MiB/job, ${MEMORY_RESERVE_MIB} MiB reserved); using ${NUM_JOBS} jobs (${JOB_LIMIT_REASON})."
else
  NUM_JOBS="$(((CPU_COUNT + 1) / 2))"
  [ "${NUM_JOBS}" -lt 1 ] && NUM_JOBS=1
  echo "Warning: available RAM detection failed; detected ${CPU_COUNT} CPUs via ${CPU_SOURCE}, using ${NUM_JOBS} jobs (half the CPU count)." >&2
fi
echo "Starting ninja build with up to ${NUM_JOBS} parallel jobs..."
ninja -j ${NUM_JOBS}

if [ -n "${MAKE_DEB}" ]
then
  cpack -G DEB
  PACKAGE_VERSION="$(grep 'PACKAGE_VERSION ' config.h | awk -F\" '{print $2}')"
  TARGET_PACKAGE_NAME="cherrytree-${PACKAGE_VERSION}~${DISTRIB_ID}${DISTRIB_RELEASE}_amd64.deb"
  mv -v cherrytree-${PACKAGE_VERSION}-Linux.deb ${TARGET_PACKAGE_NAME}
  mv -v cherrytree-${PACKAGE_VERSION}-Linux.deb.sha256 ${TARGET_PACKAGE_NAME}.sha256
fi
if [ -n "${MAKE_RPM}" ]
then
  cpack -G RPM
  PACKAGE_VERSION="$(grep 'PACKAGE_VERSION ' config.h | awk -F\" '{print $2}')"
  TARGET_PACKAGE_NAME="cherrytree-${PACKAGE_VERSION}~${DISTRIB_ID}${DISTRIB_RELEASE}_amd64.rpm"
  mv -v cherrytree-${PACKAGE_VERSION}-Linux.rpm ${TARGET_PACKAGE_NAME}
  mv -v cherrytree-${PACKAGE_VERSION}-Linux.rpm.sha256 ${TARGET_PACKAGE_NAME}.sha256
fi
if [ -n "${MAKE_APPIMAGE}" ]
then
  # https://github.com/linuxdeploy/linuxdeploy-plugin-gtk
  [ -f linuxdeploy-plugin-gtk.sh ] || wget -c "https://raw.githubusercontent.com/linuxdeploy/linuxdeploy-plugin-gtk/master/linuxdeploy-plugin-gtk.sh"
  [ -f linuxdeploy-x86_64.AppImage ] || wget -c "https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-x86_64.AppImage"
  [ -f TinyTeX-1-v2022.04.04.tar.xz ] || wget -c "https://github.com/giuspen/cherrytree/releases/download/v1.7.1/TinyTeX-1-v2022.04.04.tar.xz"
  chmod +x linuxdeploy-x86_64.AppImage linuxdeploy-plugin-gtk.sh
  rm -rf AppDir
  mkdir AppDir
  tar xf TinyTeX-1-v2022.04.04.tar.xz -C AppDir/
  mv AppDir/.TinyTeX AppDir/usr
  mkdir -p AppDir/usr/share
  [ -d /usr/share/gtksourceview-4 ] && cp -rv /usr/share/gtksourceview-4 AppDir/usr/share/ || echo "!! /usr/share/gtksourceview-4 NOT FOUND !!"
  DESTDIR=AppDir ninja install
  ./linuxdeploy-x86_64.AppImage \
        --appdir AppDir \
        --plugin gtk \
        --output appimage \
        --icon-file ../icons/cherrytree.svg \
        --desktop-file ../data/cherrytree.desktop
  PACKAGE_VERSION="$(grep 'PACKAGE_VERSION ' config.h | awk -F\" '{print $2}')"
  TARGET_PACKAGE_NAME="CherryTree-${PACKAGE_VERSION}-x86_64.AppImage"
  mv -v CherryTree-x86_64.AppImage ${TARGET_PACKAGE_NAME}
fi

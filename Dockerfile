# syntax=docker/dockerfile:1
#
# Targets:
#   dev      - toolchain + all -devel packages; the source is bind-mounted
#              (see docker-compose.yml) and built incrementally inside.
#   build    - compiles openMSX from the checked-out source and installs it.
#   runtime  - slim image: only the installed openMSX + runtime libraries.
#
# Fedora is used because openMSX master needs a C++23 compiler plus SDL3 and
# SDL3_ttf, which Fedora ships as regular packages (RHEL/UBI and Alpine lag
# behind or lack them).

ARG FEDORA_VERSION=45

# ---------------------------------------------------------------- dev ------
FROM fedora:${FEDORA_VERSION} AS dev
RUN dnf install -y --setopt=install_weak_deps=False \
        gcc-c++ make python3 pkgconf-pkg-config git ccache gdb util-linux \
        SDL3-devel SDL3_ttf-devel freetype-devel libpng-devel \
        tcl-devel zlib-ng-compat-devel glew-devel mesa-libGL-devel \
        libogg-devel libvorbis-devel libtheora-devel alsa-lib-devel pulseaudio-libs \
        mesa-dri-drivers mesa-demos \
    && dnf clean all
ENV PATH=/usr/lib64/ccache:$PATH \
    CCACHE_DIR=/ccache \
    HOME=/home/openmsx
# Home and cache directories; docker/entrypoint.sh gives them to the user the
# container runs as (see docker-compose.yml).
RUN mkdir -p "$HOME" /ccache
COPY docker/entrypoint.sh /usr/local/bin/entrypoint.sh
ENV OPENMSX_REF=/src
WORKDIR /src
ENTRYPOINT ["/usr/local/bin/entrypoint.sh"]
CMD ["bash"]

# -------------------------------------------------------------- build ------
FROM dev AS build
COPY . /src
RUN make -j"$(nproc)" OPENMSX_FLAVOUR=opt \
    && make install OPENMSX_FLAVOUR=opt SYMLINK_FOR_BINARY=false \
        INSTALL_BASE=/opt/openMSX INSTALL_VERBOSE=false

# ------------------------------------------------------------ runtime ------
FROM registry.fedoraproject.org/fedora-minimal:${FEDORA_VERSION} AS runtime
RUN microdnf install -y --setopt=install_weak_deps=0 \
        util-linux SDL3 SDL3_ttf freetype libpng tcl zlib-ng-compat glew \
        libogg libvorbis libtheora alsa-lib pulseaudio-libs mesa-libGL mesa-libGLU libglvnd-opengl mesa-dri-drivers \
    && microdnf clean all
COPY --from=build /opt/openMSX /opt/openMSX
ENV HOME=/home/openmsx
RUN mkdir -p "$HOME" && chown 1000:1000 "$HOME"
COPY docker/entrypoint.sh /usr/local/bin/entrypoint.sh
ENV OPENMSX_REF=/home/openmsx/.openMSX
# Non-root by default, so a plain "docker run" does not run as root.
# docker-compose.yml starts the container as root (user: root) on purpose, so
# that docker/entrypoint.sh can switch to the owner of the mounted directories.
USER 1000:1000
ENTRYPOINT ["/usr/local/bin/entrypoint.sh", "/opt/openMSX/bin/openmsx"]

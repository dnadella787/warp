FROM gcc:16.2@sha256:5738433af0b366a8cd0108c4e009c92c252d10c1123ac5383fd63133a670d1cf

RUN apt-get update && apt-get install -y --no-install-recommends \
        ca-certificates ccache cmake curl gdb git libpq-dev libssl-dev ninja-build openssl \
    && rm -rf /var/lib/apt/lists/*

RUN curl -fsSL https://archives.boost.io/release/1.90.0/source/boost_1_90_0.tar.bz2 -o boost.tar.bz2 \
    && echo "49551aff3b22cbc5c5a9ed3dbc92f0e23ea50a0f7325b0d198b705e8ee3fc305  boost.tar.bz2" | sha256sum -c - \
    && tar -xjf boost.tar.bz2 && cd boost_1_90_0 \
    && ./bootstrap.sh --with-libraries=json \
    && ./b2 -d0 -j4 cxxstd=20 link=shared install \
    && ldconfig && cd .. && rm -rf boost_1_90_0 boost.tar.bz2

WORKDIR /warp

# ---------- Stage 1: build ----------
FROM ubuntu:26.04 AS build

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update \
 && apt-get install -y --no-install-recommends gcc-15 libc6-dev \
 && rm -rf /var/lib/apt/lists/*

# Garante exatamente GCC 15.2.0; o build falha se a versão for outra
RUN update-alternatives --install /usr/bin/gcc gcc /usr/bin/gcc-15 100 \
 && test "$(gcc -dumpfullversion)" = "15.2.0" \
    || { echo "ERRO: GCC $(gcc -dumpfullversion) != 15.2.0" >&2; exit 1; }

WORKDIR /src
COPY main/ ./main/
COPY modules/ ./modules/

# main.c inclui todos os .c dos módulos (caminhos relativos a main/main.c).
# -std=gnu17 + _GNU_SOURCE: extensões GNU e POSIX
# (getline, getopt, strdup, clock_gettime, isatty, ...)
RUN gcc -std=gnu17 -D_GNU_SOURCE -O2 -Wall -Wextra \
        -o /usr/local/bin/craft-db main/main.c -lm

# ---------- Stage 2: runtime ----------
FROM ubuntu:26.04

COPY --from=build /usr/local/bin/craft-db /usr/local/bin/craft-db

# Diretório de dados (catálogo e arquivos de tabelas/índices)
RUN mkdir -p /data && chown ubuntu:ubuntu /data
USER ubuntu
WORKDIR /data
VOLUME /data

# O container executa apenas o main (craft-db)
ENTRYPOINT ["craft-db", "-d", "/data"]

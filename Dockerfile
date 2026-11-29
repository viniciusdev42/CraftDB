# ---------- Estágio 1: compilação ----------
FROM ubuntu:26.04 AS build

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update \
 && apt-get install -y --no-install-recommends gcc-15 libc6-dev \
 && ln -sf /usr/bin/gcc-15 /usr/local/bin/gcc \
 && rm -rf /var/lib/apt/lists/*

# Garante que o compilador é o GCC 15.x
RUN gcc --version | head -n1 && gcc -dumpfullversion | grep -E '^15\.'

WORKDIR /src

# Só o necessário para gerar o binário (test/ fica de fora)
COPY main/    ./main/
COPY modules/ ./modules/

# main.c inclui todos os módulos por caminhos relativos a ele (../modules/...),
# então é a única unidade de tradução. Nenhuma macro *_MAIN é definida.
RUN gcc -Wall -Wextra -O2 -o /usr/local/bin/craft-db main/main.c

# ---------- Estágio 2: execução ----------
FROM ubuntu:26.04

# craft-db.dat, o catálogo e os arquivos de tabelas/índices são gravados no
# diretório de trabalho
WORKDIR /data
VOLUME ["/data"]

COPY --from=build /usr/local/bin/craft-db /usr/local/bin/craft-db

ENTRYPOINT ["/usr/local/bin/craft-db"]

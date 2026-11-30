# ---------- Estágio 1: compilação ----------
FROM ubuntu:26.04 AS build

ENV DEBIAN_FRONTEND=noninteractive

# libreadline-dev: cabeçalhos e biblioteca usados pela edição de linha do shell
# (Ctrl+L, setas, histórico), ativada por -DCRAFT_USAR_READLINE.
RUN apt-get update \
 && apt-get install -y --no-install-recommends gcc-15 libc6-dev libreadline-dev \
 && ln -sf /usr/bin/gcc-15 /usr/local/bin/gcc \
 && rm -rf /var/lib/apt/lists/*

# Garante que o compilador é o GCC 15.x
RUN gcc --version | head -n1 && gcc -dumpfullversion | grep -E '^15\.'

WORKDIR /src

# Só o necessário para gerar o binário (test/ fica de fora)
COPY src/main/    ./main/
COPY src/modules/ ./modules/

# main.c inclui todos os módulos por caminhos relativos a ele (../modules/...),
# então é a única unidade de tradução. Nenhuma macro *_MAIN é definida.
# -DCRAFT_USAR_READLINE ativa o readline; -lreadline deve vir DEPOIS do .c.
RUN gcc -Wall -Wextra -O2 -DREADLINE -o /usr/local/bin/craft-db main/main.c -lreadline

# ---------- Estágio 2: execução ----------
FROM ubuntu:26.04

ENV DEBIAN_FRONTEND=noninteractive

# Biblioteca compartilhada do readline em tempo de execução. Nas versões recentes
# do Ubuntu o pacote se chama libreadline8t64; o fallback cobre o nome antigo.
RUN apt-get update \
 && (apt-get install -y --no-install-recommends libreadline8t64 \
     || apt-get install -y --no-install-recommends libreadline8) \
 && rm -rf /var/lib/apt/lists/*

# Necessário para o readline saber limpar a tela (Ctrl+L) quando o contêiner
# é iniciado sem TERM definido.
ENV TERM=xterm

# craft-db.dat, o catálogo e os arquivos de tabelas/índices são gravados no
# diretório de trabalho. Scripts .sql também podem ser colocados aqui
# (ex.: -v "$PWD":/data) e lidos com ".read arquivo.sql" ou passados como argumento.
WORKDIR /data
VOLUME ["/data"]

COPY --from=build /usr/local/bin/craft-db /usr/local/bin/craft-db

# Para o shell interativo (Ctrl+L, setas, histórico) execute com -it:
#   docker run -it --rm -v "$PWD":/data craft-db
ENTRYPOINT ["/usr/local/bin/craft-db"]

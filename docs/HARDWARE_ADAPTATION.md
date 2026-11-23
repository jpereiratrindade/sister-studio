# Adaptação ao Hardware e Suporte a Novos Modelos

O **Sister-Studio** possui um sistema de detecção dinâmica e perfilamento de hardware (*Adaptive Hardware Scaling*) que equilibra fidelidade, velocidade e consumo de memória tanto em estações de trabalho de alto desempenho quanto em computadores mais limitados.

---

## 1. Perfil do Desktop Atual (Micro-Star MS-7D75)

- **Processador:** AMD Ryzen™ 9 7950X (16 núcleos / 32 threads)
- **Memória RAM:** 64.0 GiB
- **Placa de Vídeo (GPU):** AMD Radeon™ RX 7900 XTX (24.0 GiB VRAM GDDR6, RDNA 3 / `gfx1100`)
- **Sistema Operacional:** Fedora Linux 44 (Silverblue), Kernel 7.3+
- **Perfil Atribuído:** `high_performance` (Alto Desempenho)

### Comportamento neste Desktop:
- **Aceleração por Hardware:** Ativa via container Podman com ROCm 7.2.1 (`/dev/kfd` e `/dev/dri`).
- **Precisão:** `bfloat16` nativo da arquitetura RDNA 3.
- **Modelos Padrão:** `Qwen3-TTS 1.7B Base` selecionado como padrão de máxima fidelidade, além de `Whisper Large v3 Turbo` para transcrição e validação acústica.
- **Residência de Memória (*Warm Cache*):** Com 24 GB de VRAM, os modelos permanecem na memória da GPU para responder com velocidade instantânea sem necessidade de recarregar checkpoints do disco a cada síntese.

---

## 2. Adaptação para Hardwares Mais Limitados

O sistema **não exclui nem compromete máquinas modestas** (como laptops, servidores sem GPU dedicada ou PCs com 8 GB / 16 GB de RAM):

| Recurso | Hardware de Alto Desempenho | Hardware Limitado (Laptops / CPU pura) |
| :--- | :--- | :--- |
| **Aceleração** | GPU ROCm (AMD) / CUDA (Nvidia) | CPU pura com fallback automático |
| **Alocação de Threads** | 16 threads dedicadas à inferência | Limitado a `max(1, cores - 1)` (evita congelar a interface gráfica) |
| **Modelo Padrão** | `Qwen3-TTS 1.7B Base` | `Qwen3-TTS 0.6B Base` (Adaptativo Leve) |
| **ASR (Transcrição)** | `Whisper Large v3 Turbo` | `Whisper Base` |
| **Gestão de Memória** | Cache mantido em VRAM | Descarregamento agressivo pós-síntese (`gc.collect()` + `empty_cache()`) |
| **Precisão Numérica** | `bfloat16` ou `float16` | `float32` (otimizado para instruções AVX/AVX-512) |

---

## 3. Consolidação no Motor Neural Qwen3-TTS

Os motores legados **Pocket TTS** e **Chatterbox** foram descontinuados e removidos da interface de síntese do Sister-Studio:
* **Fidelidade Superior:** O Qwen3-TTS (com treinamento profundo e suporte robusto ao português) oferece naturalidade e consistência tímbrica incomparavelmente superiores às abordagens legadas.
* **Flexibilidade com a Variante 0.6B:** Computadores com hardware modesto ou sem GPU utilizam o **`Qwen3-TTS 0.6B Base`**, que consome pouca memória RAM e executa com excelente velocidade em CPU, sem a necessidade de manter motores legados com dependências conflitantes.
* **Preservação de Dados:** Os nomes físicos e diretórios de persistência do banco (`pocket_tts_postgres`) e mídia (`var/pocket-tts/`) são preservados para garantir integridade histórica e compatibilidade contratual de governança.

---

## 4. Como Adicionar Novos Modelos

Novos modelos podem ser configurados de forma declarativa sem necessidade de alterar o código-fonte:

### Opção A: Via Arquivo Declarativo `config/voice_models.json`
Basta adicionar a entrada correspondente no arquivo:

```json
{
  "version": "1.0.0",
  "models": [
    {
      "id": "qwen3-tts-1.7b-base",
      "label": "Qwen3-TTS 1.7B Base · PT-BR",
      "repo": "Qwen/Qwen3-TTS-12Hz-1.7B-Base",
      "engine_family": "qwen3-tts",
      "min_vram_mb": 4096,
      "min_ram_mb": 16384,
      "recommended_profile": "high_performance",
      "languages": ["portuguese"],
      "custom_voice_required": true
    },
    {
      "id": "qwen3-tts-novo-modelo",
      "label": "Qwen3-TTS Novo Modelo Custom",
      "repo": "usuario/novo-modelo-qwen-tts",
      "engine_family": "qwen3-tts",
      "min_vram_mb": 8192,
      "min_ram_mb": 16384,
      "recommended_profile": "high_performance",
      "languages": ["portuguese"],
      "custom_voice_required": true
    }
  ]
}
```

### Opção B: Via Variável de Ambiente
Defina a variável `SISTER_VOICE_MODELS` no ambiente antes de iniciar:
```bash
export SISTER_VOICE_MODELS='{"qwen3-tts-custom": "usuario/repo-custom"}'
```

---

## 5. Inicialização Automática com o Sistema

O Sister-Studio é gerenciado por uma unidade de serviço do usuário no systemd (`sister-studio.service`):

- **Verificar status:**
  ```bash
  ./scripts/autostart.sh status
  ```
- **Ativar inicialização no boot:**
  ```bash
  ./scripts/autostart.sh enable
  loginctl enable-linger $USER
  ```
- **Desativar inicialização no boot:**
  ```bash
  ./scripts/autostart.sh disable
  ```

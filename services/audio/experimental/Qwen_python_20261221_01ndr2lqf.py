from transformers import Qwen2AudioForConditionalGeneration, AutoProcessor
import librosa

model = Qwen2AudioForConditionalGeneration.from_pretrained(
    "Qwen/Qwen2-Audio-7B-Instruct", device_map="auto"
)
processor = AutoProcessor.from_pretrained("Qwen/Qwen2-Audio-7B-Instruct")

# Aceita áudio diretamente, sem transcrição prévia
audio, sr = librosa.load("seu_audio.wav", sr=16000)
inputs = processor(text="<|AUDIO|> Descreva este som", audios=[audio], return_tensors="pt")
output = model.generate(**inputs.to(model.device))
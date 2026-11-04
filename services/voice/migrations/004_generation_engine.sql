ALTER TABLE generations
    ADD COLUMN IF NOT EXISTS engine text NOT NULL DEFAULT 'pocket-tts';

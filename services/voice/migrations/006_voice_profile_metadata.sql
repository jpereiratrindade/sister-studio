ALTER TABLE voice_profiles
    ADD COLUMN IF NOT EXISTS speaker_name text NOT NULL DEFAULT '',
    ADD COLUMN IF NOT EXISTS notes text NOT NULL DEFAULT '';

ALTER TABLE voice_profiles
    ADD COLUMN IF NOT EXISTS reference_text text;

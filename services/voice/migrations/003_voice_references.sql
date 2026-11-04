ALTER TABLE voice_profiles
    ADD COLUMN IF NOT EXISTS reference_path text,
    ADD COLUMN IF NOT EXISTS sample_metrics jsonb NOT NULL DEFAULT '{}'::jsonb;

CREATE UNIQUE INDEX IF NOT EXISTS voice_profiles_reference_path_idx
    ON voice_profiles(reference_path)
    WHERE reference_path IS NOT NULL;

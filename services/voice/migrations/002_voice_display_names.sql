WITH pending AS (
    SELECT
        profile_id,
        row_number() OVER (
            PARTITION BY user_id
            ORDER BY created_at, profile_id
        ) AS voice_number
    FROM voice_profiles
    WHERE name LIKE 'Minha voz%'
)
UPDATE voice_profiles AS profile
SET name = 'Voz clonada ' || pending.voice_number
FROM pending
WHERE profile.profile_id = pending.profile_id;

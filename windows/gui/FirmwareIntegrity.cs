using System;
using System.IO;
using System.Security.Cryptography;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace B535Installer
{
    internal static class FirmwareIntegrity
    {
        public static string Verify(JsonElement manifest, string payloadPath)
        {
            if (manifest.ValueKind != JsonValueKind.Object ||
                !manifest.TryGetProperty("model", out var model) ||
                model.ValueKind != JsonValueKind.String ||
                model.GetString() != "Huawei B535-232a")
                throw new InvalidDataException("Манифест предназначен для другой модели.");

            if (!manifest.TryGetProperty("payload_sha256", out var value) ||
                value.ValueKind != JsonValueKind.String ||
                !Regex.IsMatch(value.GetString(), @"\A[0-9a-fA-F]{64}\z"))
                throw new InvalidDataException("В манифесте нет корректной суммы SHA-256.");

            using var payload = File.OpenRead(payloadPath);
            if (!Convert.ToHexString(SHA256.HashData(payload)).Equals(value.GetString(), StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException("Файл payload.tar.gz отличается от манифеста.");

            return manifest.TryGetProperty("release_id", out var release) && release.ValueKind == JsonValueKind.String
                ? release.GetString()
                : "B535-232a";
        }
    }
}

// Use the same Unicode comparison across saved files and meeting records.
// SQLite's built-in lower() handles ASCII only.
export function searchKey(text: string) {
  return text.normalize("NFC").toUpperCase()
}

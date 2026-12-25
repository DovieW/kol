# Budgeting for Kol with LiteLLM

To roll out gateway and model changes from one place, use the
[Kol organization service](../service/README.md). The Windows setup option
`-ConfigUrl` points at that service. `-Org` selects your LiteLLM customer
organization alias. Kol sends customer details only to the gateway.
Changing the display name in the service's `.env` leaves budget assignments intact.

With [managed work keys](../service/README.md#managed-work-key), omit `-PromptKey` and `-Key`.
Use `-Org staff` for LiteLLM customer budgets, replacing `staff` with your alias.
Managed keys require Kol and the service at version 4.2.8 or later and an authenticated proxy.

For an internal rollout, create a customer organization with a **default
member budget** in LiteLLM. Give everyone the same gateway settings in Kol
and select **System username**. A new member can get their own allowance
on the first request. You can then adjust individual budgets in LiteLLM
without updating Kol.

## Configure the gateway

Choose the scheme your gateway uses.

| Kol setting | LiteLLM setup | Headers Kol sends |
| --- | --- | --- |
| Organization member | Create a customer organization with a default member budget. Use its exact alias. | `x-litellm-customer-org-alias` and `x-litellm-customer-member-id` |
| Customer | Give each [classic end user](https://docs.litellm.ai/docs/tutorials/codex_customer_tracking) a budget matching their ID, for example through `POST /customer/new`. | `x-litellm-customer-id` |

[Customer Management](https://docs.litellm.ai/docs/proxy/customers) requires
LiteLLM Gateway 1.111 or later and a migrated PostgreSQL database. For example,
an administrator can send the following JSON to
[`POST /management/v1/customer_organizations`](https://docs.litellm.ai/docs/proxy/customer_management/track-customer-spend)
to give each new member of `staff` $10 every 30 days.

```json
{
  "alias": "staff",
  "default_budgets": [
    { "name": "standard", "max_budget": 10, "budget_duration": "30d" }
  ],
  "default_budget_template": "standard"
}
```

An organization or team limit caps combined spend. The template gives each
member a separate budget. Check the exact alias and existing members'
effective budgets before distributing settings. An unfamiliar alias can
create another organization without your template. LiteLLM documents a
[free limit of five members per team](https://docs.litellm.ai/docs/proxy/customers).
At capacity, a request can succeed without registering a new member or
tracking their spend. Check capacity before adding more people.

### Automatic budgets for classic customer IDs

If you use **Customer** and want a common starting allowance, create a
budget with `POST /budget/new` and put its ID in
[`litellm_settings.max_end_user_budget_id`](https://docs.litellm.ai/docs/proxy/fail_closed_budgets)
on the gateway. This fallback also applies to other classic customers on
that gateway who lack an individual budget. Check the scope before turning
it on. Keep the organization field empty in the starter file below.

Allow for accounting delays. In a local test with LiteLLM 1.114.0, a new
ID could submit multiple transcriptions before the gateway persisted its
spend and began refusing requests. Pre-create each customer and assign a
budget before first use if that delay matters.

### Application keys

Give Kol a model-restricted **virtual key**. Keep admin keys on the server.
To reject missing member IDs, set the virtual key's
[`metadata.required_customer_headers`](https://docs.litellm.ai/docs/proxy/customer_management/jwt-customer-identity)
to `["x-litellm-customer-org-alias","x-litellm-customer-member-id"]`.
Users can change client settings, and requiring a header only checks that it
is present. For enforceable per-person limits, give each person a separately
budgeted key or bind identity to authenticated claims at the gateway.

## Connect Kol

1. In **Settings → AI providers**, enter the gateway base URL, including
   `/v1` if needed, and the model aliases exposed by your gateway. An existing
   direct OpenAI-compatible provider also works.
2. Choose **LiteLLM budgets → Set up**. Select the scheme above. For
   **Organization member**, enter the organization alias.
3. Check the preview under **System username**. Kol uses the account running
   the desktop app on Windows, macOS or Linux. It omits the hostname.
   Windows account names are lowercased for customer and member IDs. Custom
   IDs, organization aliases and macOS and Linux usernames retain their case.
   Use **Custom ID** when people share a login or use different usernames
   across computers. Member IDs must be unique across the gateway. IDs and
   aliases support 1–256 printable ASCII characters. If Kol cannot use the
   username, it stops the request and asks for a custom ID.
4. Choose **Enable** and, for a new provider, **Add provider**. Save the virtual
   key, then select the gateway in **Dictation** and optionally **Cleanup**.
   **Edit → Disable** stops sending identity headers for this provider.

Kol attaches the account ID to direct requests to that provider. When you
share error reports with a connected organization, Kol also includes that
organization’s configured account ID for support. See [Error reports](windows-setup.md#error-reports).

Gateway usage includes
dictation, meeting transcription, cleanup, sample tests and retries. A retry
uses the current provider setting. The ID stays out of recording history
and model prompts. Desktop Mods, built-in providers, Files, YouTube and the
terminal use their own connections.

## Reuse one setup across computers

On Windows, use [one PowerShell command](windows-setup.md) for new and
existing installations. Supply `-Gateway`, `-Speech` and optionally `-TextModel`.
Add `-Org` for an organization member. Kol can use the signed-in account
name on each machine without a separate settings file.

For the `staff` organization above, replace the URL and model aliases, then
run this in PowerShell under each person's Windows account.

```powershell
& ([scriptblock]::Create([Net.WebClient]::new().DownloadString('https://github.com/DovieW/kol/releases/latest/download/install.ps1'))) -Gateway 'https://gateway.example/v1' -Speech 'team-voice' -Text 'team-cleanup' -Cleanup On -PromptKey -Org 'staff'
```

For classic customer budgets, remove `-Org 'staff'`. To override the account
name, add `-CustomerId 'employee-123'` with a unique ID per person. This
command also migrates compatible Kolboo data and disables Kolboo at sign-in.
For existing installations, see [switching gateways](windows-setup.md#switch-gateways-during-an-upgrade).
[Verify accounting](#verify-accounting) before rolling out to everyone.

### Starter file for other platforms

For a fresh install, edit the first four values and run this once with Node.js
on the administrator's machine. It generates a starter file with no key or
personal ID. Kol derives the provider ID from the exact base URL, which must
have no trailing slash. For a classic customer budget, set `organization`
to an empty string.

```sh
node --input-type=module > kol-settings.json <<'JS'
import { createHash } from "node:crypto"
const base = "https://gateway.example/v1"
const speech = "team-voice"
const text = "team-cleanup"
const organization = "staff"
const id = "custom-" + createHash("sha256").update(base).digest("hex").slice(0, 32)
const litellm = { identity: "username" }
if (organization) litellm.organization = organization
const provider = { id, base, name: "Team gateway", source: "local", speech, text, litellm }
console.log(JSON.stringify({
  sourceChosen: true, customProviders: [provider], provider: id, model: speech,
  ...(text && { cleanupProvider: id, cleanupModel: text })
}, null, 2))
JS
```

Before first launch, place the generated file as `settings.json` in each
user's [private Kol directory](../README.md#data-and-privacy). Leave existing
profiles intact and use **AI providers** for those users. First-run setup
still runs. Each person can save their virtual key in the system wallet.
Cleanup remains optional.

## Verify accounting

Use **Test sample**, then try a short dictation with cleanup on. Both can
incur charges. After accounting completes, check the expected ID in LiteLLM
and verify both models have pricing. A successful transcript alone does
not confirm spend tracking. Usage can exceed the allowance before the
gateway refuses another request.

When the gateway reports an exhausted budget, Kol shows **Budget reached**
and pauses without automatically retrying. If only cleanup was refused,
**Use original** keeps the transcript. After a reset or budget increase,
choose **Retry** to submit again.

## Show budgets in the organization dashboard

On the [configuration service](../service/README.md#litellm-budgets), set
`KOL_LITELLM_ADMIN_URL` to the HTTPS proxy root and supply a separate
`KOL_LITELLM_ADMIN_KEY` authorized to read customer information. Restart
Compose. Open **People** over the local SSH tunnel after the next health
report. Kol matches the reported customer ID or organization member ID and
displays the spend, available limit and reset date returned by LiteLLM.
Allow five minutes for the cache to refresh. Keep the administrative key
on the server. A client with account reporting disabled cannot be matched
to a budget.

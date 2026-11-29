/* C unit tests for administrator inventory input validation. */
#include "../common.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    int64_t amount = 0;

    /* Item name: text required; numeric-only, negative and malformed rejected. */
    assert(valid_item_name("Cricket Bat"));
    assert(valid_item_name("2026 World Cup Trophy"));
    assert(!valid_item_name("1"));
    assert(!valid_item_name("-1"));
    assert(!valid_item_name("123456"));
    assert(!valid_item_name(""));
    assert(!valid_item_name("AB"));
    assert(!valid_item_name("Bad|Name"));

    /* Category must match one of the supported standard values exactly. */
    assert(valid_item_category("Sports"));
    assert(valid_item_category("Clothing"));
    assert(valid_item_category("War Artifacts"));
    assert(valid_item_category("Electronics"));
    assert(valid_item_category("Collectibles"));
    assert(valid_item_category("Home & Living"));
    assert(valid_item_category("Books"));
    assert(valid_item_category("Other"));
    assert(!valid_item_category("bat"));
    assert(!valid_item_category("sports"));
    assert(!valid_item_category("Unknown"));

    /* Description has a minimum of 20 characters and a maximum of 255. */
    assert(valid_item_description("Official leather cricket bat"));
    assert(!valid_item_description("Nice bat"));
    assert(!valid_item_description(""));
    assert(!valid_item_description("Description with | separator"));

    /* Whole rupee amounts must be positive ASCII digits and overflow-safe. */
    assert(parse_positive_amount("1000", &amount) && amount == 1000);
    assert(!parse_positive_amount("0", &amount));
    assert(!parse_positive_amount("-100", &amount));
    assert(!parse_positive_amount("+100", &amount));
    assert(!parse_positive_amount("100.50", &amount));
    assert(!parse_positive_amount("abc", &amount));
    assert(!parse_positive_amount("9223372036854775808", &amount));

    puts("PASS: item name, standard category, description length and whole-rupee amount validation");
    return 0;
}
